#include "derivative/engines.hpp"

namespace derivative {
namespace {

// Positions are occurrences of byte sets. Bit 0 is the initial state.
struct Positions {
  const RxArena& a;
  std::vector<ByteSet> sets{ByteSet{}};
  std::vector<std::uint64_t> follow{0};
  bool ok = true;

  struct Piece {
    std::uint64_t first = 0, last = 0;
    bool nullable = true;
  };
  void link(std::uint64_t from, std::uint64_t to) {
    for (std::size_t i = 0; i < follow.size(); ++i)
      if (from >> i & 1) follow[i] |= to;
  }
  Piece seq(const Piece& x, const Piece& y) {
    link(x.last, y.first);
    return {x.first | (x.nullable ? y.first : 0), y.last | (y.nullable ? x.last : 0),
            x.nullable && y.nullable};
  }
  Piece build(RxId id, int depth = 0) {
    const RxNode n = a.node(id);
    if (!ok || depth > 500) { ok = false; return {}; }
    switch (n.kind) {
      case RxKind::none: return {0, 0, false};
      case RxKind::eps: return {};
      case RxKind::set: {
        if (sets.size() == 64) { ok = false; return {}; }
        const std::uint64_t bit = std::uint64_t{1} << sets.size();
        sets.push_back(a.set_of(id));
        follow.push_back(0);
        return {bit, bit, false};
      }
      case RxKind::cat: {
        const Piece x = build(n.a, depth + 1);
        const Piece y = build(n.b, depth + 1);
        return seq(x, y);
      }
      case RxKind::alt: {
        Piece out{0, 0, false};
        for (std::uint32_t i = 0; i < n.b; ++i) {
          const Piece x = build(a.kid(id, i), depth + 1);
          out = {out.first | x.first, out.last | x.last, out.nullable || x.nullable};
        }
        return out;
      }
      case RxKind::rep: {
        Piece out;
        const std::uint32_t copies = n.max == unbounded ? std::max(n.min, 1u) : n.max;
        for (std::uint32_t i = 0; i < copies && ok; ++i) {
          Piece x = build(n.a, depth + 1);
          if (n.max == unbounded && i + 1 == copies) link(x.last, x.first);
          if (i >= n.min) x.nullable = true;
          out = seq(out, x);
        }
        return out;
      }
      default: ok = false; return {};
    }
  }
};

}  // namespace

Glushkov::Machine Glushkov::build(const RxArena& a, RxId root) {
  Machine m;
  if (a.node(root).has_look) return m;
  Positions p{a};
  const auto whole = p.build(root);
  if (!p.ok) return m;
  m.ok = true;
  p.follow[0] = whole.first;
  m.accept = whole.last | (whole.nullable ? 1 : 0);
  for (unsigned b = 0; b < 256; ++b)
    for (std::size_t i = 1; i < p.sets.size(); ++i)
      if (p.sets[i].test(b)) m.reach[b] |= std::uint64_t{1} << i;
  for (std::size_t chunk = 0; chunk < 8; ++chunk)
    for (unsigned bits = 0; bits < 256; ++bits)
      for (std::size_t i = 0; i < 8; ++i)
        if (bits >> i & 1 && chunk * 8 + i < p.follow.size())
          m.follow[chunk][bits] |= p.follow[chunk * 8 + i];
  return m;
}

Glushkov::Glushkov(const RxArena& fa, RxId fwd, const RxArena& ra, RxId rev)
    : fwd_(build(fa, fwd)), rev_(build(ra, rev)) {}

bool Glushkov::is_match(std::string_view text) const {
  std::uint64_t d = 1;
  if (d & fwd_.accept) return true;
  for (char c : text) {
    d = fwd_.step(d, static_cast<std::uint8_t>(c)) | 1;
    if (d & fwd_.accept) return true;
  }
  return false;
}

std::optional<Span> Glushkov::find(std::string_view text, std::size_t at) const {
  std::size_t begin = npos;
  std::uint64_t d = 1;
  for (std::size_t i = text.size();; --i) {
    if (d & rev_.accept) begin = i;
    if (i == at) break;
    d = rev_.step(d, static_cast<std::uint8_t>(text[i - 1])) | 1;
  }
  if (begin == npos) return std::nullopt;
  std::size_t end = begin;
  d = 1;
  for (std::size_t i = begin; d; ++i) {
    if (d & fwd_.accept) end = i;
    if (i == text.size()) break;
    d = fwd_.step(d, static_cast<std::uint8_t>(text[i]));
  }
  return Span{begin, end};
}

}  // namespace derivative
