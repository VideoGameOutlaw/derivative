// Patterns compiled to minimal DFAs by the C++ compiler.
//
//   constexpr derivative::static_regex<"[0-9]{4}-[0-9]{2}"> date;
//   static_assert(date.matches("2026-11"));
//
// A bad pattern is a compile error that names the problem and its offset.
#pragma once
#include <array>
#include <optional>
#include <string_view>

#include "derivative/dfa.hpp"
#include "derivative/parser.hpp"

namespace derivative {

template <std::size_t N>
struct fixed_string {
  char data[N] = {};
  consteval fixed_string(const char (&s)[N]) {
    for (std::size_t i = 0; i < N; ++i) data[i] = s[i];
  }
  constexpr std::string_view view() const { return {data, N - 1}; }
};

struct Span {
  std::size_t begin = 0, end = 0;
  constexpr bool operator==(const Span&) const = default;
};

namespace detail {

enum class Shape { whole, contains, reverse_starts };

struct Diagnostic {
  ErrorCode code;
  std::size_t offset;
};

template <ErrorCode Code, std::size_t Offset>
struct pattern_is_valid {
  // The two template arguments in the compiler's message are the diagnosis.
  static_assert(Code == ErrorCode::none, "derivative: invalid pattern, see the ErrorCode and offset");
  static constexpr bool value = Code == ErrorCode::none;
};

constexpr std::size_t static_state_limit = 1024;

constexpr DfaResult static_build(std::string_view pattern, Syntax syntax, Shape shape) {
  const ParseResult p = parse(pattern, syntax);
  RxArena arena;
  RxId root = Lowering(p.ast, arena, shape == Shape::reverse_starts).run();
  if (shape != Shape::whole) root = arena.cat(RxArena::top_id, root);
  if (shape == Shape::contains) root = arena.cat(root, RxArena::top_id);
  DfaResult r = build_dfa(arena, root, static_state_limit);
  if (r.complete) r.dfa = minimise(r.dfa);
  return r;
}

template <std::size_t States, std::size_t Classes>
struct StaticDfa {
  std::array<std::uint8_t, 256> cls{};
  std::array<std::uint16_t, States * Classes> next{};
  std::array<bool, States> accept{};
  std::array<bool, States> dead{};
  static constexpr std::size_t states = States, classes = Classes;

  constexpr std::size_t step(std::size_t s, char c) const {
    return next[s * Classes + cls[static_cast<std::uint8_t>(c)]];
  }
};

template <std::size_t States, std::size_t Classes>
consteval auto freeze(const Dfa& d) {
  StaticDfa<States, Classes> out;
  for (std::size_t b = 0; b < 256; ++b) out.cls[b] = d.classes.of[b];
  for (std::size_t i = 0; i < d.next.size(); ++i) out.next[i] = static_cast<std::uint16_t>(d.next[i]);
  for (std::size_t s = 0; s < States; ++s) {
    out.accept[s] = d.accept[s] != 0;
    out.dead[s] = !out.accept[s];
    for (std::size_t c = 0; c < Classes; ++c)
      if (d.next[s * Classes + c] != s) out.dead[s] = false;
  }
  return out;
}

struct Shape2 {
  std::size_t states, classes;
};

template <fixed_string P, Syntax S, Shape K>
struct StaticTable {
  static constexpr Shape2 size = [] {
    const DfaResult r = static_build(P.view(), S, K);
    return Shape2{r.complete ? r.dfa.size() : 0, static_cast<std::size_t>(r.dfa.classes.count)};
  }();
  static_assert(size.states != 0, "derivative: the pattern needs too many states at compile time");
  static constexpr auto dfa = freeze<size.states, size.classes>(static_build(P.view(), S, K).dfa);
};

}  // namespace detail

template <fixed_string P, Syntax S = Syntax{}>
class static_regex {
  static constexpr detail::Diagnostic diagnostic = [] {
    const ParseResult r = parse(P.view(), S);
    return detail::Diagnostic{r.error, r.offset};
  }();
  static_assert(detail::pattern_is_valid<diagnostic.code, diagnostic.offset>::value);
  static constexpr bool has_looks = parse(P.view(), S).ast.has_looks;

  template <detail::Shape K>
  static constexpr const auto& table() {
    return detail::StaticTable<P, S, K>::dfa;
  }

 public:
  // Does the whole text match?
  constexpr bool matches(std::string_view text) const {
    const auto& t = table<detail::Shape::whole>();
    std::size_t s = 0;
    for (char c : text) s = t.step(s, c);
    return t.accept[s];
  }
  // Does any part of the text match?
  constexpr bool contains(std::string_view text) const {
    const auto& t = table<detail::Shape::contains>();
    std::size_t s = 0;
    for (char c : text) s = t.step(s, c);
    return t.accept[s];
  }
  // Leftmost-longest match. Two passes, each linear in the text.
  constexpr std::optional<Span> find(std::string_view text) const
    requires(!has_looks)
  {
    const auto& back = table<detail::Shape::reverse_starts>();
    std::size_t s = 0, begin = text.size() + 1;
    for (std::size_t i = text.size();; --i) {
      if (back.accept[s] && utf8_boundary(text, i)) begin = i;
      if (i == 0) break;
      s = back.step(s, text[i - 1]);
    }
    if (begin > text.size()) return std::nullopt;
    const auto& fwd = table<detail::Shape::whole>();
    std::size_t end = begin;
    s = 0;
    for (std::size_t i = begin;; ++i) {
      if (fwd.accept[s]) end = i;
      if (i == text.size() || fwd.dead[s]) break;
      s = fwd.step(s, text[i]);
    }
    return Span{begin, end};
  }
  static constexpr std::size_t states() { return detail::StaticTable<P, S, detail::Shape::whole>::size.states; }
  static constexpr std::string_view pattern() { return P.view(); }
};

}  // namespace derivative
