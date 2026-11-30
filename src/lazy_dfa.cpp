#include <algorithm>

#include "derivative/engines.hpp"
#include "derivative/literals.hpp"

namespace derivative {
namespace {

class NfaStepper final : public Stepper {
 public:
  NfaStepper(const Program& p, Semantics s) : p_(p), first_(s == Semantics::leftmost_first) {
    looks = p.has_looks;
    classes = p.classes;
    seen_.assign(p.insts.size(), 0);
    added_.assign(p.insts.size(), 0);
  }
  std::vector<std::uint32_t> start(bool anchored) override {
    return {anchored ? p_.start : p_.unanchored};
  }
  bool step(const StateKey& from, int byte, std::vector<std::uint32_t>& to) override {
    ++epoch_;
    bool match = false;
    const Side after = side_of(byte);
    for (std::uint32_t pc0 : from.items) {
      stack_.assign(1, pc0);
      while (!stack_.empty()) {
        std::uint32_t pc = stack_.back();
        stack_.pop_back();
        while (pc != 0 && seen_[pc] != epoch_) {
          seen_[pc] = epoch_;
          const Inst& in = p_.insts[pc];
          if (in.op == Op::split) {
            stack_.push_back(in.out1);
            pc = in.out;
          } else if (in.op == Op::save) {
            pc = in.out;
          } else if (in.op == Op::look) {
            pc = holds(in.look, from.before, after) ? in.out : 0;
          } else if (in.op == Op::match) {
            match = true;
            if (first_) return true;
            pc = 0;
          } else {
            const std::uint32_t t = byte < 0 ? 0 : p_.follow(in, static_cast<std::uint8_t>(byte));
            if (t != 0 && added_[t] != epoch_) {
              added_[t] = epoch_;
              to.push_back(t);
            }
            pc = 0;
          }
        }
      }
    }
    if (!first_) std::sort(to.begin(), to.end());
    return match;
  }

 private:
  const Program& p_;
  bool first_;
  std::uint64_t epoch_ = 0;
  std::vector<std::uint64_t> seen_, added_;
  std::vector<std::uint32_t> stack_;
};

class PartialStepper final : public Stepper {
 public:
  PartialStepper(const Ast& ast, Semantics s) : arena_(true), first_(s == Semantics::leftmost_first) {
    root_ = Lowering(ast, arena_, false).run();
    loop_ = arena_.rep(RxArena::any_id, 0, unbounded, true);
    looks = ast.has_looks;
    classes = arena_.byte_classes(looks);
  }
  std::vector<std::uint32_t> start(bool anchored) override {
    return {anchored ? root_ : arena_.cat(loop_, root_)};
  }
  bool step(const StateKey& from, int byte, std::vector<std::uint32_t>& to) override {
    if (arena_.size() > 4'000'000) throw ResourceLimit();
    bool match = false;
    for (RxId term : from.items) {
      std::vector<RxId> items;
      arena_.partial(term, byte, from.before, items);
      for (RxId x : items) {
        if (x == RxArena::accept_item) {
          match = true;
          if (first_) return true;
        } else if (std::find(to.begin(), to.end(), x) == to.end()) {
          to.push_back(x);
        }
      }
    }
    if (!first_) std::sort(to.begin(), to.end());
    return match;
  }

 private:
  RxArena arena_;
  RxId root_, loop_;
  bool first_;
};

class DerivativeStepper final : public Stepper {
 public:
  DerivativeStepper(const Ast& ast, bool reverse) {
    root_ = Lowering(ast, arena_, reverse).run();
    looks = ast.has_looks;
    classes = arena_.byte_classes(looks);
  }
  std::vector<std::uint32_t> start(bool anchored) override {
    return {anchored ? root_ : arena_.cat(RxArena::top_id, root_)};
  }
  bool step(const StateKey& from, int byte, std::vector<std::uint32_t>& to) override {
    if (arena_.size() > 4'000'000) throw ResourceLimit();
    const RxId rx = from.items[0];
    if (byte >= 0) {
      const RxId d = arena_.derive(rx, byte, from.before);
      if (d != RxArena::none_id) to.push_back(d);
    }
    return arena_.nullable(rx, from.before, side_of(byte));
  }

 private:
  RxArena arena_{false};
  RxId root_;
};

}  // namespace

std::unique_ptr<Stepper> make_nfa_stepper(const Program& p, Semantics s) {
  return std::make_unique<NfaStepper>(p, s);
}
std::unique_ptr<Stepper> make_partial_stepper(const Ast& ast, Semantics s) {
  return std::make_unique<PartialStepper>(ast, s);
}
std::unique_ptr<Stepper> make_derivative_stepper(const Ast& ast, bool reverse) {
  return std::make_unique<DerivativeStepper>(ast, reverse);
}

LazyDfa::LazyDfa(std::unique_ptr<Stepper> s) : stepper_(std::move(s)) {
  stride_ = static_cast<std::uint32_t>(stepper_->classes.count) + 1;  // last column: edge of text
  for (int b = 0; b < 256; ++b) wide_[b] = stepper_->classes.of[b];
  reset();
}

void LazyDfa::reset() {
  table_.clear();
  keys_.clear();
  ids_.clear();
  for (auto& row : starts_)
    for (auto& x : row) x = unknown;
  intern({{}, Side::other});  // state 0 is dead
  std::fill(table_.begin(), table_.end(), 0u);
}

std::uint32_t LazyDfa::intern(StateKey key) {
  if (!stepper_->looks || key.items.empty()) key.before = Side::other;
  const auto [it, fresh] = ids_.try_emplace(std::move(key), static_cast<std::uint32_t>(keys_.size()) * stride_);
  if (fresh) {
    keys_.push_back(&it->first);
    table_.resize(table_.size() + stride_, unknown);
  }
  return it->second;
}

std::uint32_t LazyDfa::start(bool anchored, Side before) {
  std::uint32_t& s = starts_[anchored][static_cast<int>(before)];
  if (s == unknown) s = intern({stepper_->start(anchored), before});
  return s;
}

// Fills one table entry. May renumber `state` if the cache had to be dropped.
std::uint32_t LazyDfa::expand(std::uint32_t& state, int byte) {
  if (table_.size() > 2'000'000) {
    const StateKey keep = *keys_[state / stride_];
    ++flushes_;
    reset();
    state = intern(keep);
  }
  StateKey to;
  const bool match = stepper_->step(*keys_[state / stride_], byte, to.items);
  to.before = side_of(byte);
  const std::uint32_t id = intern(std::move(to)) | (match ? match_bit : 0);
  const std::uint32_t column = byte < 0 ? stride_ - 1 : wide_[byte];
  return table_[state + column] = id;
}

std::size_t LazyDfa::forward(std::string_view text, std::size_t at, bool anchored, bool earliest,
                             const Prefilter* skip) {
  std::size_t last = npos;
  std::uint32_t s = start(anchored, side_of(byte_before(text, at)));
  std::uint32_t home = skip ? s : unknown;
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.data());
  const std::size_t n = text.size();
  std::size_t flushes = flushes_;
  for (std::size_t i = at; i < n;) {
    if (s == home) {
      i = skip->next(text, i);
      if (i == npos) return last;
    }
    std::uint32_t t = table_[s + wide_[bytes[i]]];
    // Tight loop over ordinary transitions.
    while (t - 1 < match_bit - 1 && t != home && i + 1 < n) {
      s = t;
      ++i;
      t = table_[s + wide_[bytes[i]]];
    }
    if (t == unknown) {
      t = expand(s, bytes[i]);
      if (flushes != flushes_) {
        flushes = flushes_;
        if (skip) home = start(anchored, Side::other);
      }
    }
    if (t & match_bit) {
      last = i;
      if (earliest) return last;
      t &= ~match_bit;
    }
    if (t == 0) return last;
    s = t;
    ++i;
  }
  std::uint32_t t = table_[s + stride_ - 1];
  if (t == unknown) t = expand(s, -1);
  return t & match_bit ? n : last;
}

std::size_t LazyDfa::backward(std::string_view text, std::size_t from, std::size_t to, bool anchored,
                              std::vector<std::size_t>* marks) {
  std::size_t last = npos;
  std::uint32_t s = start(anchored, side_of(byte_at(text, from)));
  for (std::size_t i = from;; --i) {
    const int b = byte_before(text, i);
    std::uint32_t t = table_[s + (b < 0 ? stride_ - 1 : wide_[b])];
    if (t == unknown) t = expand(s, b);
    if (t & match_bit) {
      last = i;
      if (marks) marks->push_back(i);
    }
    s = t & ~match_bit;
    if (i == to || s == 0) return last;
  }
}

}  // namespace derivative
