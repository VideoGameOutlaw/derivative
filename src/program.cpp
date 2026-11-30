#include "derivative/program.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>

#include "derivative/utf8.hpp"

namespace derivative {
namespace {

constexpr std::size_t max_insts = 400000;

// Compiles back to front: each call receives the instruction to continue with.
class Compiler {
 public:
  Compiler(const Ast& ast, bool reverse) : ast_(ast), reverse_(reverse) {
    add({});  // 0: fail
  }
  Program run() {
    const std::uint32_t match = add({.op = Op::match});
    p_.slots = 2 * (ast_.captures + 1);
    p_.start = compile(ast_.root, match);
    const std::uint32_t loop = add({.op = Op::split});
    const std::uint32_t any = add_bytes({{0, 255, loop}});
    p_.insts[loop].out = p_.start;
    p_.insts[loop].out1 = any;
    p_.unanchored = loop;
    p_.has_looks = ast_.has_looks;
    for (const Edge& e : p_.edges) p_.classes.refine(ByteSet::range(e.lo, e.hi));
    if (ast_.has_looks) {
      ByteSet word = ByteSet::range('0', '9') | ByteSet::range('a', 'z') | ByteSet::range('A', 'Z') |
                     ByteSet::range('_', '_');
      p_.classes.refine(word);
      p_.classes.refine(ByteSet::range('\n', '\n'));
    }
    p_.classes.finish();
    return std::move(p_);
  }

 private:
  const Ast& ast_;
  bool reverse_;
  Program p_;
  std::map<std::vector<std::uint32_t>, std::uint32_t> shared_;

  std::uint32_t add(Inst i) {
    if (p_.insts.size() >= max_insts) throw std::length_error("derivative: pattern too large");
    p_.insts.push_back(i);
    return static_cast<std::uint32_t>(p_.insts.size() - 1);
  }
  std::uint32_t add_bytes(const std::vector<Edge>& edges) {
    std::vector<std::uint32_t> key;
    for (const Edge& e : edges) {
      key.push_back(static_cast<std::uint32_t>(e.lo) << 8 | e.hi);
      key.push_back(e.to);
    }
    const auto [it, fresh] = shared_.try_emplace(key, 0);
    if (!fresh) return it->second;
    Inst i{.op = Op::bytes};
    i.arg = static_cast<std::uint32_t>(p_.edges.size());
    i.out1 = static_cast<std::uint32_t>(edges.size());
    p_.edges.insert(p_.edges.end(), edges.begin(), edges.end());
    return it->second = add(i);
  }
  std::uint32_t forward_class(const std::vector<Utf8Seq>& s, std::size_t from, std::size_t to,
                              int depth, std::uint32_t next) {
    std::vector<Edge> edges;
    for (std::size_t i = from; i < to;) {
      std::size_t j = i + 1;
      while (j < to && s[j].lo[depth] == s[i].lo[depth] && s[j].hi[depth] == s[i].hi[depth]) ++j;
      const std::uint32_t t = s[i].n == depth + 1 ? next : forward_class(s, i, j, depth + 1, next);
      if (!edges.empty() && edges.back().to == t && edges.back().hi + 1 == s[i].lo[depth])
        edges.back().hi = s[i].hi[depth];
      else
        edges.push_back({s[i].lo[depth], s[i].hi[depth], t});
      i = j;
    }
    return add_bytes(edges);
  }
  // Reversed sequences overlap, so this part is a tree of alternatives.
  std::uint32_t reverse_class(const std::vector<Utf8Seq>& seqs, std::uint32_t next) {
    std::vector<std::uint32_t> entries;
    std::vector<Edge> single;
    for (const Utf8Seq& s : seqs) {
      if (s.n == 1) {
        single.push_back({s.lo[0], s.hi[0], next});
        continue;
      }
      std::uint32_t pc = next;
      for (int d = 0; d < s.n; ++d) pc = add_bytes({{s.lo[d], s.hi[d], pc}});
      entries.push_back(pc);
    }
    if (!single.empty()) entries.push_back(add_bytes(single));
    std::sort(entries.begin(), entries.end());
    entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
    std::uint32_t pc = entries.back();
    for (std::size_t i = entries.size() - 1; i-- > 0;)
      pc = add({.op = Op::split, .out = entries[i], .out1 = pc});
    return pc;
  }
  std::uint32_t choose(std::uint32_t body, std::uint32_t skip, bool greedy) {
    return add({.op = Op::split, .out = greedy ? body : skip, .out1 = greedy ? skip : body});
  }
  // Each construct gets two continuations: where to go if nothing has been
  // consumed since the innermost loop iteration began, and where to go
  // otherwise. An empty iteration leaves its loop at once, which is what Perl
  // does. A single program state cannot tell the two cases apart, so nullable
  // loop bodies are compiled once per case.
  struct Next {
    std::uint32_t empty, full;
    bool same() const { return empty == full; }
  };
  std::uint32_t compile(std::uint32_t id, std::uint32_t next) { return compile(id, Next{next, next}); }

  Next before(std::uint32_t id, Next k) {
    const std::uint32_t full = compile(id, k.full);
    return {k.same() || !ast_.nullable(id) ? full : compile(id, k), full};
  }
  std::uint32_t plus(std::uint32_t body, bool greedy, Next k) {
    const std::uint32_t loop = add({.op = Op::split});
    const bool nullable = !reverse_ && ast_.nullable(body);
    const std::uint32_t entry = nullable ? compile(body, {k.full, loop}) : compile(body, loop);
    p_.insts[loop].out = greedy ? entry : k.full;
    p_.insts[loop].out1 = greedy ? k.full : entry;
    return k.same() || !nullable ? entry : compile(body, {k.empty, loop});
  }
  std::uint32_t repeat(const Node& n, Next k) {
    const std::uint32_t body = n.kids[0];
    if (n.max == unbounded) {
      if (n.min == 0) return choose(plus(body, n.greedy, k), k.empty, n.greedy);  // x* is (x+)?
      if (n.min == 1) return plus(body, n.greedy, k);
      k = {plus(body, n.greedy, k), k.same() ? 0 : plus(body, n.greedy, {k.full, k.full})};
      if (k.full == 0) k.full = k.empty;
    } else {
      const Next out = k;
      for (std::uint32_t i = n.min; i < n.max; ++i) {
        const Next in = before(body, k);
        const std::uint32_t full = choose(in.full, out.full, n.greedy);
        k = {out.same() ? full : choose(in.empty, out.empty, n.greedy), full};
      }
    }
    for (std::uint32_t i = n.max == unbounded ? 1 : 0; i < n.min; ++i) k = before(body, k);
    return k.empty;
  }
  std::uint32_t compile(std::uint32_t id, Next k) {
    const Node& n = ast_.nodes[id];
    if (reverse_) k.empty = k.full;
    switch (n.kind) {
      case Kind::empty: return k.empty;
      case Kind::set: {
        const auto seqs = utf8_sequences(n.set);
        if (seqs.empty()) return 0;
        return reverse_ ? reverse_class(seqs, k.full) : forward_class(seqs, 0, seqs.size(), 0, k.full);
      }
      case Kind::look:
        return add({.op = Op::look, .look = reverse_ ? reversed(n.look) : n.look, .out = k.empty});
      case Kind::concat: {
        const std::size_t count = n.kids.size();
        for (std::size_t i = 0; i < count; ++i) k = before(n.kids[reverse_ ? i : count - 1 - i], k);
        return k.empty;
      }
      case Kind::alternate: {
        std::uint32_t pc = compile(n.kids.back(), k);
        for (std::size_t i = n.kids.size() - 1; i-- > 0;)
          pc = add({.op = Op::split, .out = compile(n.kids[i], k), .out1 = pc});
        return pc;
      }
      case Kind::repeat: return repeat(n, k);
      case Kind::group: {
        if (n.capture < 0 || reverse_) return compile(n.kids[0], k);
        const auto slot = static_cast<std::uint32_t>(2 * n.capture);
        const auto close = [&](std::uint32_t to) { return add({.op = Op::save, .out = to, .arg = slot + 1}); };
        const std::uint32_t full = close(k.full);
        const Next inner{k.same() || !ast_.nullable(id) ? full : close(k.empty), full};
        return add({.op = Op::save, .out = compile(n.kids[0], inner), .arg = slot});
      }
      default: throw std::logic_error("derivative: extended operators have no Thompson program");
    }
  }
};

}  // namespace

Program compile_program(const Ast& ast, bool reverse) { return Compiler(ast, reverse).run(); }

}  // namespace derivative
