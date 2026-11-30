#include "derivative/engines.hpp"

namespace derivative {

PikeVm::PikeVm(const Program& p) : p_(p) {
  for (List* l : {&now_, &then_}) {
    l->sparse.assign(p.insts.size(), 0);
    l->dense.reserve(p.insts.size());
    l->caps.resize(p.insts.size() * static_cast<std::size_t>(p.slots));
  }
}

void PikeVm::follow(List& l, std::uint32_t pc0, std::string_view text, std::size_t at, Slots& caps) {
  const auto slots = static_cast<std::size_t>(p_.slots);
  stack_.push_back({pc0, unbounded, 0});
  while (!stack_.empty()) {
    const Frame f = stack_.back();
    stack_.pop_back();
    if (f.slot != unbounded) {
      caps[f.slot] = f.old;
      continue;
    }
    std::uint32_t pc = f.pc;
    while (true) {
      const std::uint32_t i = l.sparse[pc];
      if (i < l.dense.size() && l.dense[i] == pc) break;
      l.sparse[pc] = static_cast<std::uint32_t>(l.dense.size());
      l.dense.push_back(pc);
      const Inst& in = p_.insts[pc];
      if (in.op == Op::split) {
        stack_.push_back({in.out1, unbounded, 0});
        pc = in.out;
      } else if (in.op == Op::save) {
        stack_.push_back({0, in.arg, caps[in.arg]});
        caps[in.arg] = at;
        pc = in.out;
      } else if (in.op == Op::look) {
        if (!holds(in.look, side_of(byte_before(text, at)), side_of(byte_at(text, at)))) break;
        pc = in.out;
      } else {
        std::copy(caps.begin(), caps.end(), l.caps.begin() + static_cast<std::ptrdiff_t>(l.sparse[pc] * slots));
        break;
      }
    }
  }
}

bool PikeVm::run(std::string_view text, const Request& rq, Slots& best) {
  const auto slots = static_cast<std::size_t>(p_.slots);
  const bool longest = rq.semantics == Semantics::leftmost_longest;
  bool matched = false;
  Slots caps(slots, npos);
  now_.dense.clear();
  for (std::size_t at = rq.at;; ++at) {
    if (!matched && (at == rq.at || !rq.anchored)) {
      std::fill(caps.begin(), caps.end(), npos);
      caps[0] = at;
      follow(now_, p_.start, text, at, caps);
    }
    if (now_.dense.empty()) break;
    then_.dense.clear();
    const int b = byte_at(text, at);
    bool ended_here = false;
    for (std::size_t i = 0; i < now_.dense.size(); ++i) {
      const std::uint32_t pc = now_.dense[i];
      const Inst& in = p_.insts[pc];
      const std::size_t* mine = now_.caps.data() + i * slots;
      if (in.op == Op::match) {
        if (rq.pinned != npos && rq.pinned != at) continue;
        const bool better = !matched || !longest || mine[0] < best[0] ||
                            (mine[0] == best[0] && at > best[1] && !ended_here);
        if (better) {
          best.assign(mine, mine + slots);
          best[1] = at;
          matched = ended_here = true;
        }
        if (!longest) break;  // lower priority threads are cut
      } else if (in.op == Op::bytes && b >= 0) {
        if (matched && mine[0] > best[0]) continue;
        const std::uint32_t to = p_.follow(in, static_cast<std::uint8_t>(b));
        if (to == 0) continue;
        caps.assign(mine, mine + slots);
        follow(then_, to, text, at + 1, caps);
      }
    }
    std::swap(now_, then_);
    if (b < 0 || at == rq.pinned) break;
  }
  return matched;
}

}  // namespace derivative
