// Complete DFAs: construction by derivatives and minimisation by Hopcroft.
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

#include "derivative/rx.hpp"

namespace derivative {

// A complete automaton that recognises whole strings.
struct Dfa {
  ByteClasses classes;
  std::uint32_t start = 0;
  std::vector<std::uint32_t> next;   // states * classes.count
  std::vector<std::uint8_t> accept;

  constexpr std::size_t size() const { return accept.size(); }
  constexpr std::uint32_t step(std::uint32_t s, std::uint8_t byte) const {
    return next[s * static_cast<std::uint32_t>(classes.count) + classes.of[byte]];
  }
  constexpr bool matches(std::string_view text) const {
    std::uint32_t s = start;
    for (char c : text) s = step(s, static_cast<std::uint8_t>(c));
    return accept[s] != 0;
  }
};

struct DfaResult {
  Dfa dfa;
  bool complete = false;  // false if the state limit was reached
};

// States are pairs of an expression and the kind of the previous byte. Without
// zero-width tests the second half is constant.
constexpr DfaResult build_dfa(RxArena& arena, RxId root, std::size_t limit) {
  DfaResult r;
  const bool looks = arena.node(root).has_look;
  r.dfa.classes = arena.byte_classes(looks);
  const int classes = r.dfa.classes.count;
  struct State {
    RxId rx;
    Side side;
  };
  std::vector<State> states;
  std::vector<std::uint32_t> slots(128, 0);
  const auto find = [&](RxId rx, Side side) {
    if (!arena.node(rx).has_look) side = Side::other;
    const auto hash = [](RxId x, Side s) {
      std::uint32_t h = (x * 4 + static_cast<std::uint32_t>(s)) * 0x9E3779B1u;
      return h ^ h >> 15;
    };
    std::size_t i = hash(rx, side) & (slots.size() - 1);
    for (; slots[i] != 0; i = (i + 1) & (slots.size() - 1)) {
      const State& s = states[slots[i] - 1];
      if (s.rx == rx && s.side == side) return slots[i] - 1;
    }
    states.push_back({rx, side});
    const auto id = static_cast<std::uint32_t>(states.size());
    slots[i] = id;
    r.dfa.accept.push_back(arena.nullable(rx, side, Side::edge));
    if (states.size() * 2 > slots.size()) {
      const std::size_t mask = slots.size() * 2 - 1;
      slots.assign(mask + 1, 0);
      for (std::uint32_t k = 0; k < states.size(); ++k) {
        std::size_t j = hash(states[k].rx, states[k].side) & mask;
        while (slots[j] != 0) j = (j + 1) & mask;
        slots[j] = k + 1;
      }
    }
    return id - 1;
  };
  r.dfa.start = find(root, Side::edge);
  for (std::size_t i = 0; i < states.size(); ++i) {
    if (states.size() > limit || arena.size() > limit * 64) return r;
    const State s = states[i];
    for (int c = 0; c < classes; ++c) {
      const int byte = r.dfa.classes.representative[c];
      const RxId d = arena.derive(s.rx, byte, s.side);
      r.dfa.next.push_back(find(d, side_of(byte)));
    }
  }
  r.complete = true;
  return r;
}

// Hopcroft's partition refinement. Block 0 of the result contains the start.
constexpr Dfa minimise(const Dfa& d) {
  const auto n = static_cast<std::uint32_t>(d.size());
  const auto k = static_cast<std::uint32_t>(d.classes.count);
  // Inverse transitions in compressed form, per class.
  std::vector<std::uint32_t> head(static_cast<std::size_t>(n) * k + 1, 0), inverse(static_cast<std::size_t>(n) * k);
  for (std::uint32_t s = 0; s < n; ++s)
    for (std::uint32_t c = 0; c < k; ++c) ++head[d.next[s * k + c] * k + c + 1];
  for (std::size_t i = 1; i < head.size(); ++i) head[i] += head[i - 1];
  std::vector<std::uint32_t> fill = head;
  for (std::uint32_t s = 0; s < n; ++s)
    for (std::uint32_t c = 0; c < k; ++c) inverse[fill[d.next[s * k + c] * k + c]++] = s;

  // `order` lists states grouped by block; a block is a slice of it.
  std::vector<std::uint32_t> order, where(n), block(n), begin, end, marked;
  const auto add_block = [&](std::uint32_t b, std::uint32_t e) {
    begin.push_back(b);
    end.push_back(e);
    marked.push_back(0);
  };
  for (int accepting = 0; accepting < 2; ++accepting) {
    const auto from = static_cast<std::uint32_t>(order.size());
    for (std::uint32_t s = 0; s < n; ++s)
      if ((d.accept[s] != 0) == (accepting == 1)) order.push_back(s);
    const auto to = static_cast<std::uint32_t>(order.size());
    if (to == from) continue;
    for (std::uint32_t i = from; i < to; ++i) {
      where[order[i]] = i;
      block[order[i]] = static_cast<std::uint32_t>(begin.size());
    }
    add_block(from, to);
  }
  struct Splitter {
    std::uint32_t block, cls;
  };
  std::vector<Splitter> work;
  std::vector<std::uint8_t> queued;  // block * k + class
  queued.resize(static_cast<std::size_t>(n) * k, 0);
  const auto enqueue = [&](std::uint32_t b, std::uint32_t c) {
    work.push_back({b, c});
    queued[b * k + c] = 1;
  };
  if (begin.size() == 2) {
    const std::uint32_t small = end[0] - begin[0] <= end[1] - begin[1] ? 0 : 1;
    for (std::uint32_t c = 0; c < k; ++c) enqueue(small, c);
  }
  std::vector<std::uint32_t> sources, touched;
  while (!work.empty()) {
    const Splitter w = work.back();
    work.pop_back();
    queued[w.block * k + w.cls] = 0;
    sources.clear();
    for (std::uint32_t i = begin[w.block]; i < end[w.block]; ++i) {
      const std::uint32_t t = order[i];
      for (std::uint32_t j = head[t * k + w.cls]; j < head[t * k + w.cls + 1]; ++j)
        sources.push_back(inverse[j]);
    }
    touched.clear();
    for (const std::uint32_t s : sources) {
      const std::uint32_t b = block[s];
      if (marked[b] == 0) touched.push_back(b);
      const std::uint32_t target = begin[b] + marked[b]++;
      const std::uint32_t other = order[target];
      order[where[s]] = other;
      where[other] = where[s];
      order[target] = s;
      where[s] = target;
    }
    for (const std::uint32_t b : touched) {
      const std::uint32_t m = marked[b];
      marked[b] = 0;
      if (m == end[b] - begin[b]) continue;
      const auto fresh = static_cast<std::uint32_t>(begin.size());
      add_block(begin[b], begin[b] + m);
      begin[b] += m;
      for (std::uint32_t i = begin[fresh]; i < end[fresh]; ++i) block[order[i]] = fresh;
      for (std::uint32_t c = 0; c < k; ++c) {
        if (queued[b * k + c] || end[fresh] - begin[fresh] <= end[b] - begin[b]) enqueue(fresh, c);
        else enqueue(b, c);
      }
    }
  }
  // Number blocks in breadth-first order from the start, so that equal
  // languages give identical tables. Unreachable blocks are dropped.
  std::vector<std::uint32_t> number(begin.size(), 0xFFFFFFFF), queue;
  Dfa out;
  out.classes = d.classes;
  const auto visit = [&](std::uint32_t b) {
    if (number[b] == 0xFFFFFFFF) {
      number[b] = static_cast<std::uint32_t>(queue.size());
      queue.push_back(b);
    }
    return number[b];
  };
  visit(block[d.start]);
  for (std::size_t i = 0; i < queue.size(); ++i) {
    const std::uint32_t s = order[begin[queue[i]]];
    out.accept.push_back(d.accept[s]);
    for (std::uint32_t c = 0; c < k; ++c) out.next.push_back(visit(block[d.next[s * k + c]]));
  }
  return out;
}

}  // namespace derivative
