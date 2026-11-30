// The individual matching engines. Most users want derivative/regex.hpp.
#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "derivative/program.hpp"
#include "derivative/rx.hpp"
#include "derivative/static_regex.hpp"

namespace derivative {

enum class Semantics : std::uint8_t {
  leftmost_first,   // Perl: earlier alternatives win
  leftmost_longest  // POSIX: the longest match at the leftmost position wins
};

inline constexpr std::size_t npos = static_cast<std::size_t>(-1);
using Slots = std::vector<std::size_t>;  // two per group; npos if unset

constexpr int byte_before(std::string_view t, std::size_t i) {
  return i == 0 ? -1 : static_cast<std::uint8_t>(t[i - 1]);
}
constexpr int byte_at(std::string_view t, std::size_t i) {
  return i >= t.size() ? -1 : static_cast<std::uint8_t>(t[i]);
}

// What a search may do. With `pinned`, only matches that end there count.
struct Request {
  std::size_t at = 0;
  bool anchored = false;
  std::size_t pinned = npos;
  Semantics semantics = Semantics::leftmost_first;
};

// Simulates all threads of the program in lock step. O(program) per byte.
class PikeVm {
 public:
  explicit PikeVm(const Program& p);
  bool run(std::string_view text, const Request& rq, Slots& slots);

 private:
  struct List {
    std::vector<std::uint32_t> dense, sparse;
    std::vector<std::size_t> caps;
  };
  const Program& p_;
  List now_, then_;
  struct Frame {
    std::uint32_t pc, slot;
    std::size_t old;
  };
  std::vector<Frame> stack_;
  void follow(List& l, std::uint32_t pc, std::string_view text, std::size_t at, Slots& caps);
};

// Depth-first search that never visits the same (instruction, position) twice.
class Backtracker {
 public:
  explicit Backtracker(const Program& p) : p_(p) {}
  static constexpr std::size_t max_bits = std::size_t{1} << 26;
  bool fits(std::size_t length) const { return (length + 1) * p_.insts.size() <= max_bits; }
  bool run(std::string_view text, const Request& rq, Slots& slots);

 private:
  struct Frame {
    std::uint32_t pc;
    std::size_t at;
    std::uint32_t slot;
    std::size_t old;
  };
  const Program& p_;
  std::vector<std::uint64_t> seen_;
  std::vector<Frame> stack_;
};

// Captures in one forward pass for patterns where the next byte always decides
// what to do. Needs the span of the match in advance.
class OnePass {
 public:
  explicit OnePass(const Program& p);
  bool usable() const { return usable_; }
  bool run(std::string_view text, Span span, Slots& slots) const;

 private:
  struct Action {
    std::uint32_t next = 0;  // node + 1; 0 means no transition
    std::uint32_t saves = 0;
    std::uint8_t looks = 0;
  };
  bool usable_ = false;
  int classes_ = 0, slots_ = 0;
  std::uint8_t cls_[256] = {};
  std::vector<Action> table_;
  std::vector<Action> finish_;
  static bool apply(const Action& a, std::string_view t, std::size_t at, Slots& slots);
};

// Glushkov's position automaton in one machine word, for at most 63 positions.
// Reports leftmost-longest spans. Patterns with zero-width tests do not qualify.
class Glushkov {
 public:
  Glushkov(const RxArena& fwd_arena, RxId fwd, const RxArena& rev_arena, RxId rev);
  bool usable() const { return fwd_.ok && rev_.ok; }
  std::optional<Span> find(std::string_view text, std::size_t at) const;
  bool is_match(std::string_view text) const;

 private:
  struct Machine {
    bool ok = false;
    std::uint64_t accept = 0;
    std::uint64_t follow[8][256] = {};
    std::uint64_t reach[256] = {};
    std::uint64_t step(std::uint64_t d, std::uint8_t b) const {
      std::uint64_t f = 0;
      for (int i = 0; i < 8; ++i) f |= follow[i][(d >> (8 * i)) & 255];
      return f & reach[b];
    }
  };
  Machine fwd_, rev_;
  static Machine build(const RxArena& a, RxId root);
};

struct ResourceLimit : std::exception {
  const char* what() const noexcept override { return "derivative: automaton limit exceeded"; }
};

// The three ways to make the next state of a lazy DFA. A state is a list of
// numbers plus the kind of the previous byte.
struct StateKey {
  std::vector<std::uint32_t> items;
  Side before = Side::other;
  bool operator==(const StateKey&) const = default;
};

class Stepper {
 public:
  virtual ~Stepper() = default;
  virtual std::vector<std::uint32_t> start(bool anchored) = 0;
  // Reads `byte` (-1 at an edge). Returns whether a match ends before it.
  virtual bool step(const StateKey& from, int byte, std::vector<std::uint32_t>& to) = 0;
  bool looks = false;
  ByteClasses classes;
};

std::unique_ptr<Stepper> make_nfa_stepper(const Program& p, Semantics s);
// Ordered partial derivatives (Antimirov). No intersections or complements.
std::unique_ptr<Stepper> make_partial_stepper(const Ast& ast, Semantics s);
// Derivatives of the whole expression (Brzozowski). Longest matches only.
std::unique_ptr<Stepper> make_derivative_stepper(const Ast& ast, bool reverse);

class Prefilter;

// Builds states when they are first reached. The cache is bounded: when it is
// full it is dropped and rebuilt.
class LazyDfa {
 public:
  explicit LazyDfa(std::unique_ptr<Stepper> s);
  // End of the last match that the scan reports, or npos.
  std::size_t forward(std::string_view text, std::size_t at, bool anchored, bool earliest,
                      const Prefilter* skip = nullptr);
  // Walks left from `from` to `to`; returns the smallest position where a match
  // of the reversed automaton ends. Appends all of them to `marks` if given.
  std::size_t backward(std::string_view text, std::size_t from, std::size_t to, bool anchored,
                       std::vector<std::size_t>* marks = nullptr);
  std::size_t states() const { return keys_.size(); }
  std::size_t flushes() const { return flushes_; }

 private:
  static constexpr std::uint32_t unknown = 0xFFFFFFFF, match_bit = 0x80000000;
  struct KeyHash {
    std::size_t operator()(const StateKey& k) const {
      std::size_t h = static_cast<std::size_t>(k.before) + 11;
      for (auto x : k.items) h = (h ^ x) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
      return h;
    }
  };
  std::unique_ptr<Stepper> stepper_;
  std::uint32_t stride_;
  std::uint32_t wide_[256];
  std::vector<std::uint32_t> table_;
  std::vector<const StateKey*> keys_;
  std::unordered_map<StateKey, std::uint32_t, KeyHash> ids_;
  std::uint32_t starts_[2][4];
  std::size_t flushes_ = 0;

  void reset();
  std::uint32_t intern(StateKey key);
  std::uint32_t start(bool anchored, Side before);
  std::uint32_t expand(std::uint32_t& state, int byte);
};

}  // namespace derivative
