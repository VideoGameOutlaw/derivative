#include "derivative/equivalence.hpp"

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "derivative/regex.hpp"

namespace derivative {
namespace {

struct Pair {
  RxId a, b;
  Side side;
  std::uint32_t parent;
  std::uint8_t byte;
};

// Breadth-first search over pairs of derivatives. A pair where one side accepts
// and the other does not is a shortest witness, because bytes are added one at a
// time.
Comparison compare(std::string_view pa, std::string_view pb, Syntax syntax, std::size_t limit, bool both) {
  RxArena arena;
  RxId roots[2];
  bool looks = false;
  const std::string_view patterns[2] = {pa, pb};
  for (int i = 0; i < 2; ++i) {
    const ParseResult r = parse(patterns[i], syntax);
    if (!r.ok()) throw SyntaxError(r.error, r.offset);
    roots[i] = Lowering(r.ast, arena, false).run();
    looks = looks || r.ast.has_looks;
  }
  const ByteClasses classes = arena.byte_classes(looks);
  std::vector<Pair> queue;
  std::unordered_map<std::uint64_t, char> seen[5];
  const auto visit = [&](RxId a, RxId b, Side side, std::uint32_t parent, std::uint8_t byte) {
    if (!both && a == RxArena::none_id) return;  // nothing left to include
    if (a == b) return;                          // identical from here on
    if (!arena.node(a).has_look && !arena.node(b).has_look) side = Side::other;
    if (seen[static_cast<int>(side)].try_emplace(static_cast<std::uint64_t>(a) << 32 | b, 0).second)
      queue.push_back({a, b, side, parent, byte});
  };
  Comparison out;
  visit(roots[0], roots[1], Side::edge, 0, 0);
  for (std::size_t i = 0; i < queue.size(); ++i) {
    const Pair p = queue[i];
    const bool x = arena.nullable(p.a, p.side, Side::edge), y = arena.nullable(p.b, p.side, Side::edge);
    if (both ? x != y : x && !y) {
      for (std::size_t k = i; k != 0; k = queue[k].parent) out.counterexample.push_back(static_cast<char>(queue[k].byte));
      std::reverse(out.counterexample.begin(), out.counterexample.end());
      out.verdict = Verdict::fails;
      out.states = queue.size();
      return out;
    }
    if (queue.size() > limit || arena.size() > limit * 32) {
      out.states = queue.size();
      return out;
    }
    for (int c = 0; c < classes.count; ++c) {
      const std::uint8_t byte = classes.representative[c];
      const RxId a = arena.derive(p.a, byte, p.side), b = arena.derive(p.b, byte, p.side);
      visit(a, b, side_of(byte), static_cast<std::uint32_t>(i), byte);
    }
  }
  out.verdict = Verdict::holds;
  out.states = queue.size();
  return out;
}

}  // namespace

Comparison equivalent(std::string_view a, std::string_view b, Syntax s, std::size_t limit) {
  return compare(a, b, s, limit, true);
}
Comparison included(std::string_view a, std::string_view b, Syntax s, std::size_t limit) {
  return compare(a, b, s, limit, false);
}

}  // namespace derivative
