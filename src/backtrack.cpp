#include "derivative/engines.hpp"

namespace derivative {

bool Backtracker::run(std::string_view text, const Request& rq, Slots& best) {
  const bool longest = rq.semantics == Semantics::leftmost_longest;
  const std::size_t width = p_.insts.size();
  const std::size_t stop = rq.pinned == npos ? text.size() : rq.pinned;
  seen_.assign(((stop - rq.at + 1) * width + 63) / 64, 0);
  for (std::size_t from = rq.at; from <= stop; ++from) {
    // Pairs seen from an earlier start can be skipped: they led nowhere.
    Slots caps(static_cast<std::size_t>(p_.slots), npos);
    caps[0] = from;
    bool matched = false;
    stack_.clear();
    stack_.push_back({p_.start, from, unbounded, 0});
    while (!stack_.empty()) {
      const Frame f = stack_.back();
      stack_.pop_back();
      if (f.slot != unbounded) {
        caps[f.slot] = f.old;
        continue;
      }
      std::uint32_t pc = f.pc;
      std::size_t at = f.at;
      while (true) {
        const std::size_t bit = (at - rq.at) * width + pc;
        if (seen_[bit / 64] >> (bit % 64) & 1) break;
        seen_[bit / 64] |= std::uint64_t{1} << (bit % 64);
        const Inst& in = p_.insts[pc];
        if (in.op == Op::bytes) {
          if (at >= stop) break;
          pc = p_.follow(in, static_cast<std::uint8_t>(text[at]));
          if (pc == 0) break;
          ++at;
        } else if (in.op == Op::split) {
          stack_.push_back({in.out1, at, unbounded, 0});
          pc = in.out;
        } else if (in.op == Op::save) {
          stack_.push_back({0, 0, in.arg, caps[in.arg]});
          caps[in.arg] = at;
          pc = in.out;
        } else if (in.op == Op::look) {
          if (!holds(in.look, side_of(byte_before(text, at)), side_of(byte_at(text, at)))) break;
          pc = in.out;
        } else {
          if (in.op == Op::match && (rq.pinned == npos || at == rq.pinned) &&
              (!matched || (longest && at > best[1]))) {
            best = caps;
            best[1] = at;
            matched = true;
          }
          break;
        }
      }
      if (matched && !longest) return true;
    }
    if (matched) return true;
    if (rq.anchored) break;
  }
  return false;
}

}  // namespace derivative
