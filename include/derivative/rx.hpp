// Hash-consed regular expressions over bytes, and their derivatives.
//
// The arena has two modes. Unordered arenas treat alternation as a set, which is
// Brzozowski's setting: one derivative per byte, intersection and complement are
// free. Ordered arenas keep the order of alternatives and laziness, which is what
// Antimirov's partial derivatives need to reproduce leftmost-first priority.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "derivative/ast.hpp"
#include "derivative/charset.hpp"
#include "derivative/utf8.hpp"

namespace derivative {

enum class RxKind : std::uint8_t { none, eps, set, cat, alt, conj, neg, rep, look };

using RxId = std::uint32_t;

struct RxNode {
  RxKind kind = RxKind::none;
  bool lazy = false, has_look = false, nullable = false;  // nullable: only if !has_look
  Look look = Look::text_start;
  std::uint32_t a = 0, b = 0;  // cat: children. alt/conj: pool offset, count. set: set index
  std::uint32_t min = 0, max = 0;
};

class RxArena {
 public:
  static constexpr RxId none_id = 0, eps_id = 1, any_id = 2, top_id = 3;
  static constexpr RxId accept_item = 0xFFFFFFFF;

  constexpr explicit RxArena(bool ordered = false) : ordered_(ordered) {
    slots_.resize(64, 0);
    RxNode n;
    n.kind = RxKind::none;
    intern(n, {});
    n.kind = RxKind::eps;
    n.nullable = true;
    intern(n, {});
    set(ByteSet::all());
    rep(any_id, 0, unbounded, false);
  }

  constexpr std::size_t size() const { return nodes_.size(); }
  constexpr const RxNode& node(RxId id) const { return nodes_[id]; }
  constexpr const std::vector<ByteSet>& sets() const { return sets_; }
  constexpr const ByteSet& set_of(RxId id) const { return sets_[nodes_[id].a]; }
  constexpr RxId kid(RxId id, std::uint32_t i) const { return pool_[nodes_[id].a + i]; }

  constexpr RxId set(const ByteSet& s) {
    if (s.none()) return none_id;
    std::uint32_t i = 0;
    while (i < sets_.size() && !(sets_[i] == s)) ++i;
    if (i == sets_.size()) sets_.push_back(s);
    RxNode n;
    n.kind = RxKind::set;
    n.a = i;
    return intern(n, {});
  }
  constexpr RxId look(Look l) {
    RxNode n;
    n.kind = RxKind::look;
    n.look = l;
    n.has_look = true;
    return intern(n, {});
  }
  constexpr RxId cat(RxId x, RxId y) {
    if (x == none_id || y == none_id) return none_id;
    if (x == eps_id) return y;
    if (y == eps_id) return x;
    if (nodes_[x].kind == RxKind::cat) {
      const RxId head = nodes_[x].a, tail = nodes_[x].b;
      return cat(head, cat(tail, y));
    }
    if (!ordered_ && x == top_id && y == top_id) return top_id;
    RxNode n;
    n.kind = RxKind::cat;
    n.a = x;
    n.b = y;
    n.has_look = nodes_[x].has_look || nodes_[y].has_look;
    n.nullable = nodes_[x].nullable && nodes_[y].nullable;
    return intern(n, {});
  }
  constexpr RxId alt(std::vector<RxId> in) { return combine(RxKind::alt, in); }
  constexpr RxId alt(RxId x, RxId y) { return combine(RxKind::alt, {x, y}); }
  constexpr RxId conj(std::vector<RxId> in) { return combine(RxKind::conj, in); }
  constexpr RxId conj(RxId x, RxId y) { return combine(RxKind::conj, {x, y}); }
  // Complement over all byte strings.
  constexpr RxId neg(RxId x) {
    if (nodes_[x].kind == RxKind::neg) return nodes_[x].a;
    if (x == none_id) return top_id;
    if (x == top_id) return none_id;
    RxNode n;
    n.kind = RxKind::neg;
    n.a = x;
    n.has_look = nodes_[x].has_look;
    n.nullable = !nodes_[x].nullable;
    return intern(n, {});
  }
  constexpr RxId rep(RxId x, std::uint32_t min, std::uint32_t max, bool lazy) {
    if (max == 0 || x == eps_id) return eps_id;
    if (x == none_id) return min == 0 ? eps_id : none_id;
    if (min == 1 && max == 1) return x;
    if (!ordered_) {
      lazy = false;
      const RxNode k = nodes_[x];
      if (k.kind == RxKind::rep && k.min == 0 && k.max == unbounded && max == unbounded) return x;
      if (!k.has_look && k.nullable) min = 0;
    }
    if (nodes_[x].has_look && !(min == 0 && max == unbounded)) {
      // A body that can be empty only in some contexts must be unrolled.
      RxId tail = max == unbounded ? rep(x, 0, unbounded, lazy) : eps_id;
      if (max != unbounded)
        for (std::uint32_t i = min; i < max; ++i)
          tail = lazy ? alt({eps_id, cat(x, tail)}) : alt({cat(x, tail), eps_id});
      for (std::uint32_t i = 0; i < min; ++i) tail = cat(x, tail);
      return tail;
    }
    RxNode n;
    n.kind = RxKind::rep;
    n.a = x;
    n.min = min;
    n.max = max;
    n.lazy = lazy;
    n.has_look = nodes_[x].has_look;
    n.nullable = min == 0 || nodes_[x].nullable;
    return intern(n, {});
  }

  // Does the expression match the empty string between these two neighbours?
  constexpr bool nullable(RxId id, Side before, Side after) const {
    const RxNode& n = nodes_[id];
    if (!n.has_look) return n.nullable;
    switch (n.kind) {
      case RxKind::look: return holds(n.look, before, after);
      case RxKind::cat: return nullable(n.a, before, after) && nullable(n.b, before, after);
      case RxKind::alt:
        for (std::uint32_t i = 0; i < n.b; ++i)
          if (nullable(pool_[n.a + i], before, after)) return true;
        return false;
      case RxKind::conj:
        for (std::uint32_t i = 0; i < n.b; ++i)
          if (!nullable(pool_[n.a + i], before, after)) return false;
        return true;
      case RxKind::neg: return !nullable(n.a, before, after);
      case RxKind::rep: return n.min == 0 || nullable(n.a, before, after);
      default: return n.nullable;
    }
  }

  // Brzozowski derivative. `before` is the byte to the left of `byte`.
  constexpr RxId derive(RxId id, int byte, Side before) {
    const RxNode n = nodes_[id];
    if (n.kind == RxKind::none || n.kind == RxKind::eps || n.kind == RxKind::look) return none_id;
    if (n.kind == RxKind::set)
      return sets_[n.a].test(static_cast<unsigned>(byte)) ? eps_id : none_id;
    if (id == top_id) return top_id;
    const std::uint32_t key = static_cast<std::uint32_t>(byte) |
                              static_cast<std::uint32_t>(n.has_look ? before : Side::other) << 8;
    if (const RxId hit = memo_get(id, key); hit != accept_item) return hit;
    RxId out = none_id;
    switch (n.kind) {
      case RxKind::cat:
        out = cat(derive(n.a, byte, before), n.b);
        if (nullable(n.a, before, side_of(byte))) out = alt(out, derive(n.b, byte, before));
        break;
      case RxKind::alt:
      case RxKind::conj: {
        std::vector<RxId> parts;
        for (std::uint32_t i = 0; i < n.b; ++i) {
          const RxId k = pool_[n.a + i];
          parts.push_back(derive(k, byte, before));
        }
        out = combine(n.kind, parts);
        break;
      }
      case RxKind::neg: out = neg(derive(n.a, byte, before)); break;
      case RxKind::rep:
        out = cat(derive(n.a, byte, before),
                  rep(n.a, n.min ? n.min - 1 : 0, n.max == unbounded ? unbounded : n.max - 1, n.lazy));
        break;
      default: break;
    }
    memo_put(id, key, out);
    return out;
  }

  // Ordered partial derivatives: the list of ways to continue after `byte`, best
  // first. accept_item stands for "stop here". byte < 0 means the end of text.
  constexpr void partial(RxId id, int byte, Side before, std::vector<RxId>& out) {
    const RxNode n = nodes_[id];
    const auto push = [](std::vector<RxId>& v, RxId x) {
      for (RxId y : v)
        if (x == y) return;
      v.push_back(x);
    };
    switch (n.kind) {
      case RxKind::none: break;
      case RxKind::eps: push(out, accept_item); break;
      case RxKind::look:
        if (holds(n.look, before, side_of(byte))) push(out, accept_item);
        break;
      case RxKind::set:
        if (byte >= 0 && sets_[n.a].test(static_cast<unsigned>(byte))) push(out, eps_id);
        break;
      case RxKind::alt:
        for (std::uint32_t i = 0; i < n.b; ++i) {
          const RxId k = pool_[n.a + i];
          std::vector<RxId> items;
          partial(k, byte, before, items);
          for (RxId x : items) push(out, x);
        }
        break;
      case RxKind::cat: {
        std::vector<RxId> items, rest;
        partial(n.a, byte, before, items);
        for (RxId x : items) {
          if (x != accept_item) {
            push(out, cat(x, n.b));
            continue;
          }
          partial(n.b, byte, before, rest);
          for (RxId y : rest) push(out, y);
        }
        break;
      }
      case RxKind::rep: {
        const RxId tail =
            rep(n.a, n.min ? n.min - 1 : 0, n.max == unbounded ? unbounded : n.max - 1, n.lazy);
        if (n.min == 0 && n.lazy) push(out, accept_item);
        std::vector<RxId> items;
        partial(n.a, byte, before, items);
        for (RxId x : items) {
          if (x != accept_item) {
            push(out, cat(x, tail));
          } else if (n.max == unbounded && n.min <= 1) {
            push(out, accept_item);  // an empty iteration leaves the loop
          } else {
            std::vector<RxId> rest;
            partial(tail, byte, before, rest);
            for (RxId y : rest) push(out, y);
          }
        }
        if (n.min == 0) push(out, accept_item);
        break;
      }
      default: break;  // ordered arenas hold no intersections or complements
    }
  }

  constexpr ByteClasses byte_classes(bool looks) const {
    ByteClasses c;
    for (const auto& s : sets_) c.refine(s);
    if (looks) {
      ByteSet newline, word;
      newline.set('\n');
      for (int b = 0; b < 128; ++b)
        if (side_of(b) == Side::word) word.set(static_cast<unsigned>(b));
      c.refine(newline);
      c.refine(word);
    }
    c.finish();
    return c;
  }

 private:
  struct Memo {
    RxId id;
    std::uint32_t key;
    RxId value;
  };
  bool ordered_;
  std::vector<RxNode> nodes_;
  std::vector<RxId> pool_;
  std::vector<ByteSet> sets_;
  std::vector<std::uint32_t> slots_;
  std::vector<Memo> memo_;
  std::vector<std::uint32_t> memo_slots_;

  static constexpr std::uint32_t mix(std::uint32_t h, std::uint32_t v) {
    h ^= v + 0x9E3779B9u + (h << 6) + (h >> 2);
    return h * 0x85EBCA6Bu;
  }
  constexpr std::uint32_t hash(const RxNode& n, const RxId* kids, std::size_t count) const {
    std::uint32_t h = static_cast<std::uint32_t>(n.kind) * 31u + (n.lazy ? 7u : 0u) +
                      static_cast<std::uint32_t>(n.look) * 101u;
    h = mix(mix(h, n.min), n.max);
    if (n.kind != RxKind::alt && n.kind != RxKind::conj) return mix(mix(h, n.a), n.b);
    for (std::size_t i = 0; i < count; ++i) h = mix(h, kids[i]);
    return h;
  }
  constexpr RxId intern(RxNode n, const std::vector<RxId>& kids) {
    const bool list = n.kind == RxKind::alt || n.kind == RxKind::conj;
    const std::uint32_t h = hash(n, kids.data(), kids.size());
    std::size_t mask = slots_.size() - 1, i = (h ^ h >> 16) & mask;
    for (; slots_[i] != 0; i = (i + 1) & mask) {
      const RxNode& m = nodes_[slots_[i] - 1];
      if (m.kind != n.kind || m.lazy != n.lazy || m.look != n.look || m.min != n.min || m.max != n.max)
        continue;
      if (!list) {
        if (m.a == n.a && m.b == n.b) return slots_[i] - 1;
        continue;
      }
      bool same = m.b == kids.size();
      for (std::uint32_t k = 0; same && k < m.b; ++k) same = pool_[m.a + k] == kids[k];
      if (same) return slots_[i] - 1;
    }
    if (list) {
      n.a = static_cast<std::uint32_t>(pool_.size());
      n.b = static_cast<std::uint32_t>(kids.size());
      for (RxId k : kids) pool_.push_back(k);
    }
    nodes_.push_back(n);
    const auto id = static_cast<RxId>(nodes_.size() - 1);
    slots_[i] = id + 1;
    if (nodes_.size() * 2 > slots_.size()) {
      std::vector<std::uint32_t> bigger(slots_.size() * 2, 0);
      mask = bigger.size() - 1;
      for (RxId k = 0; k < nodes_.size(); ++k) {
        const RxNode& m = nodes_[k];
        const std::uint32_t g = hash(m, m.kind == RxKind::alt || m.kind == RxKind::conj ? pool_.data() + m.a : nullptr, m.b);
        std::size_t j = (g ^ g >> 16) & mask;
        while (bigger[j] != 0) j = (j + 1) & mask;
        bigger[j] = k + 1;
      }
      slots_ = bigger;
    }
    return id;
  }

  constexpr RxId combine(RxKind kind, const std::vector<RxId>& in) {
    const RxId zero = kind == RxKind::alt ? none_id : top_id;   // identity
    const RxId one = kind == RxKind::alt ? top_id : none_id;    // absorbing
    std::vector<RxId> flat;
    ByteSet merged = kind == RxKind::alt ? ByteSet{} : ByteSet::all();
    bool have_set = false;
    const auto add = [&](RxId x) {
      if (x == zero) return;
      if (!ordered_ && nodes_[x].kind == RxKind::set) {
        merged = kind == RxKind::alt ? merged | set_of(x) : merged & set_of(x);
        have_set = true;
        return;
      }
      flat.push_back(x);
    };
    for (RxId x : in) {
      if (nodes_[x].kind == kind) {
        for (std::uint32_t i = 0; i < nodes_[x].b; ++i) add(pool_[nodes_[x].a + i]);
      } else {
        add(x);
      }
    }
    if (have_set) flat.push_back(set(merged));
    if (!ordered_) {
      std::sort(flat.begin(), flat.end());
      flat.erase(std::unique(flat.begin(), flat.end()), flat.end());
      for (RxId x : flat)
        if (x == one) return one;
    } else {
      std::vector<RxId> unique;
      for (RxId x : flat)
        if (std::find(unique.begin(), unique.end(), x) == unique.end()) unique.push_back(x);
      flat = unique;
    }
    if (flat.empty()) return zero;
    if (flat.size() == 1) return flat[0];
    RxNode n;
    n.kind = kind;
    n.nullable = kind == RxKind::conj;
    for (RxId x : flat) {
      n.has_look = n.has_look || nodes_[x].has_look;
      n.nullable = kind == RxKind::alt ? n.nullable || nodes_[x].nullable : n.nullable && nodes_[x].nullable;
    }
    return intern(n, flat);
  }

  constexpr RxId memo_get(RxId id, std::uint32_t key) const {
    if (memo_slots_.empty()) return accept_item;
    const std::size_t mask = memo_slots_.size() - 1;
    const std::uint32_t h = mix(mix(17, id), key);
    for (std::size_t i = (h ^ h >> 16) & mask; memo_slots_[i] != 0; i = (i + 1) & mask) {
      const Memo& m = memo_[memo_slots_[i] - 1];
      if (m.id == id && m.key == key) return m.value;
    }
    return accept_item;
  }
  constexpr void memo_put(RxId id, std::uint32_t key, RxId value) {
    memo_.push_back({id, key, value});
    if (memo_.size() * 2 > memo_slots_.size()) {
      memo_slots_.assign(memo_slots_.empty() ? 64 : memo_slots_.size() * 2, 0);
      for (std::uint32_t k = 0; k < memo_.size(); ++k) memo_place(k);
    } else {
      memo_place(static_cast<std::uint32_t>(memo_.size() - 1));
    }
  }
  constexpr void memo_place(std::uint32_t k) {
    const std::size_t mask = memo_slots_.size() - 1;
    const std::uint32_t h = mix(mix(17, memo_[k].id), memo_[k].key);
    std::size_t i = (h ^ h >> 16) & mask;
    while (memo_slots_[i] != 0) i = (i + 1) & mask;
    memo_slots_[i] = k + 1;
  }
};

// Translates a syntax tree into a byte-level expression.
class Lowering {
 public:
  constexpr Lowering(const Ast& ast, RxArena& arena, bool reverse)
      : ast_(ast), arena_(arena), reverse_(reverse) {}
  constexpr RxId run() { return lower(ast_.root); }

  constexpr RxId code_points(const CodeSet& set) {
    const auto seqs = utf8_sequences(set);
    return sequences(seqs, 0, seqs.size(), 0);
  }

 private:
  const Ast& ast_;
  RxArena& arena_;
  bool reverse_;

  constexpr RxId sequences(const std::vector<Utf8Seq>& s, std::size_t from, std::size_t to, int depth) {
    std::vector<RxId> tails;
    std::vector<ByteSet> heads;
    for (std::size_t i = from; i < to;) {
      std::size_t j = i + 1;
      while (j < to && s[j].lo[depth] == s[i].lo[depth] && s[j].hi[depth] == s[i].hi[depth]) ++j;
      const RxId tail = s[i].n == depth + 1 ? RxArena::eps_id : sequences(s, i, j, depth + 1);
      std::size_t k = 0;
      while (k < tails.size() && tails[k] != tail) ++k;
      if (k == tails.size()) {
        tails.push_back(tail);
        heads.push_back({});
      }
      heads[k].set_range(s[i].lo[depth], s[i].hi[depth]);
      i = j;
    }
    std::vector<RxId> parts;
    for (std::size_t k = 0; k < tails.size(); ++k) {
      const RxId head = arena_.set(heads[k]);
      parts.push_back(reverse_ ? arena_.cat(tails[k], head) : arena_.cat(head, tails[k]));
    }
    return arena_.alt(parts);
  }

  constexpr RxId lower(std::uint32_t id) {
    const Node& n = ast_.nodes[id];
    switch (n.kind) {
      case Kind::empty: return RxArena::eps_id;
      case Kind::set: return code_points(n.set);
      case Kind::look: return arena_.look(reverse_ ? reversed(n.look) : n.look);
      case Kind::group: return lower(n.kids[0]);
      case Kind::repeat: return arena_.rep(lower(n.kids[0]), n.min, n.max, !n.greedy);
      case Kind::concat: {
        RxId out = RxArena::eps_id;
        const std::size_t count = n.kids.size();
        for (std::size_t i = 0; i < count; ++i)
          out = arena_.cat(lower(n.kids[reverse_ ? i : count - 1 - i]), out);
        return out;
      }
      case Kind::alternate: {
        std::vector<RxId> parts;
        for (auto k : n.kids) parts.push_back(lower(k));
        return arena_.alt(parts);
      }
      case Kind::intersect: {
        std::vector<RxId> parts;
        for (auto k : n.kids) parts.push_back(lower(k));
        return arena_.conj(parts);
      }
      case Kind::complement: {
        // Complement among strings of code points, not among byte strings.
        CodeSet all;
        all.add(0, max_code_point);
        all.normalise();
        const RxId text = arena_.rep(code_points(all), 0, unbounded, false);
        return arena_.conj(arena_.neg(lower(n.kids[0])), text);
      }
    }
    return RxArena::none_id;
  }
};

}  // namespace derivative
