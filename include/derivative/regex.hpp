// Run-time regular expressions.
#pragma once
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "derivative/engines.hpp"
#include "derivative/parser.hpp"

namespace derivative {

// Which engine to use. `automatic` is the right choice outside of tests.
enum class Backend : std::uint8_t {
  automatic, pike, backtrack, nfa_dfa, antimirov, brzozowski, glushkov
};
std::string_view name(Backend b);
inline constexpr Backend all_backends[] = {Backend::automatic,  Backend::pike,       Backend::backtrack,
                                           Backend::nfa_dfa,    Backend::antimirov,  Backend::brzozowski,
                                           Backend::glushkov};

struct Options {
  Syntax syntax;
  Semantics semantics = Semantics::leftmost_first;
};

struct SyntaxError : std::runtime_error {
  SyntaxError(ErrorCode c, std::size_t at);
  ErrorCode code;
  std::size_t offset;
};

struct Captures {
  Slots slots;
  std::size_t groups() const { return slots.size() / 2; }
  std::optional<Span> operator[](std::size_t group) const {
    if (2 * group + 1 >= slots.size() || slots[2 * group] == npos || slots[2 * group + 1] == npos)
      return std::nullopt;
    return Span{slots[2 * group], slots[2 * group + 1]};
  }
};

// Searching updates internal caches, so a Regex must not be shared between
// threads without a lock. Build one per thread instead.
class Regex {
 public:
  explicit Regex(std::string_view pattern, Options options = {});  // throws SyntaxError
  ~Regex();
  Regex(Regex&&) noexcept;
  Regex& operator=(Regex&&) noexcept;

  bool is_match(std::string_view text);
  bool full_match(std::string_view text);
  std::optional<Span> find(std::string_view text, std::size_t at = 0);
  std::optional<Captures> captures(std::string_view text, std::size_t at = 0);
  std::vector<Span> find_all(std::string_view text);

  // The same search on a chosen engine. Check supports() first: for example
  // Glushkov and Brzozowski only have leftmost-longest semantics.
  bool supports(Backend b);
  std::optional<Span> find_with(Backend b, std::string_view text, std::size_t at = 0);
  // Captures for a known match. Only pike, backtrack, or automatic (one-pass if possible).
  std::optional<Captures> captures_with(Backend b, std::string_view text, Span span);
  bool is_one_pass();

  const Ast& ast() const;
  const Options& options() const;
  int group_count() const { return ast().captures; }
  std::optional<int> group_index(std::string_view name) const;
  std::string explain();  // which strategy a search will use

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace derivative
