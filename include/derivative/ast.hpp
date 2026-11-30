// Syntax tree and diagnostics.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "derivative/charset.hpp"

namespace derivative {

enum class ErrorCode : std::uint8_t {
  none,
  invalid_utf8,
  unbalanced_parenthesis,
  unterminated_class,
  empty_class,
  bad_class_range,
  bad_escape,
  bad_property,
  bad_repeat_range,
  repeat_too_large,
  nothing_to_repeat,
  nested_repeat,
  bad_group,
  bad_group_name,
  duplicate_group_name,
  lookaround_not_regular,
  backreference_not_regular,
  atomic_not_regular,
  nesting_too_deep,
  pattern_too_large,
};

constexpr std::string_view describe(ErrorCode c) {
  switch (c) {
    case ErrorCode::none: return "no error";
    case ErrorCode::invalid_utf8: return "the pattern is not valid UTF-8";
    case ErrorCode::unbalanced_parenthesis: return "unbalanced parenthesis";
    case ErrorCode::unterminated_class: return "unterminated character class";
    case ErrorCode::empty_class: return "character class matches nothing";
    case ErrorCode::bad_class_range: return "invalid range in character class";
    case ErrorCode::bad_escape: return "unknown or incomplete escape";
    case ErrorCode::bad_property: return "unknown Unicode property";
    case ErrorCode::bad_repeat_range: return "repeat bounds are out of order";
    case ErrorCode::repeat_too_large: return "repeat bound is larger than 1000";
    case ErrorCode::nothing_to_repeat: return "there is nothing to repeat";
    case ErrorCode::nested_repeat: return "a repeat is applied to a repeat; add a group";
    case ErrorCode::bad_group: return "unknown group syntax";
    case ErrorCode::bad_group_name: return "invalid group name";
    case ErrorCode::duplicate_group_name: return "duplicate group name";
    case ErrorCode::lookaround_not_regular: return "general lookaround is not supported";
    case ErrorCode::backreference_not_regular: return "backreferences are not regular";
    case ErrorCode::atomic_not_regular:
      return "this atomic group would change the language; only redundant ones are accepted";
    case ErrorCode::nesting_too_deep: return "the pattern is nested too deeply";
    case ErrorCode::pattern_too_large: return "the compiled pattern is too large";
  }
  return "unknown error";
}

// Zero-width tests. Each one depends on the byte before and the byte after.
enum class Look : std::uint8_t { text_start, text_end, line_start, line_end, word, not_word };

constexpr Look reversed(Look l) {
  switch (l) {
    case Look::text_start: return Look::text_end;
    case Look::text_end: return Look::text_start;
    case Look::line_start: return Look::line_end;
    case Look::line_end: return Look::line_start;
    default: return l;
  }
}

// What a zero-width test can see of a neighbouring byte.
enum class Side : std::uint8_t { edge, newline, word, other };

constexpr Side side_of(int byte) {
  if (byte < 0) return Side::edge;
  if (byte == '\n') return Side::newline;
  const bool w = (byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'z') ||
                 (byte >= 'A' && byte <= 'Z') || byte == '_';
  return w ? Side::word : Side::other;
}

constexpr bool holds(Look l, Side before, Side after) {
  switch (l) {
    case Look::text_start: return before == Side::edge;
    case Look::text_end: return after == Side::edge;
    case Look::line_start: return before == Side::edge || before == Side::newline;
    case Look::line_end: return after == Side::edge || after == Side::newline;
    case Look::word: return (before == Side::word) != (after == Side::word);
    case Look::not_word: return (before == Side::word) == (after == Side::word);
  }
  return false;
}

enum class Kind : std::uint8_t {
  empty, set, concat, alternate, repeat, group, look, intersect, complement
};

inline constexpr std::uint32_t unbounded = 0xFFFFFFFF;

struct Node {
  Kind kind = Kind::empty;
  CodeSet set;                        // set
  std::vector<std::uint32_t> kids;    // everything with children
  std::uint32_t min = 0, max = 0;     // repeat
  bool greedy = true;                 // repeat
  bool atomic = false;                // group
  int capture = -1;                   // group
  Look look = Look::text_start;       // look
  std::size_t offset = 0;             // position in the pattern, for diagnostics
};

struct Ast {
  std::vector<Node> nodes;
  std::uint32_t root = 0;
  int captures = 0;  // not counting group 0
  std::vector<std::string> names;  // names[i] belongs to group i + 1; may be empty
  bool has_looks = false, has_extended = false;

  constexpr bool nullable(std::uint32_t id) const {
    const Node& n = nodes[id];
    switch (n.kind) {
      case Kind::empty: case Kind::look: return true;
      case Kind::set: return false;
      case Kind::concat: case Kind::intersect:
        for (auto k : n.kids)
          if (!nullable(k)) return false;
        return true;
      case Kind::alternate:
        for (auto k : n.kids)
          if (nullable(k)) return true;
        return false;
      case Kind::repeat: return n.min == 0 || nullable(n.kids[0]);
      case Kind::group: return nullable(n.kids[0]);
      case Kind::complement: return !nullable(n.kids[0]);
    }
    return true;
  }
};

struct Syntax {
  bool ignore_case = false;   // i
  bool multi_line = false;    // m
  bool dot_all = false;       // s
  bool verbose = false;       // x
  bool unicode = false;       // u: \w \d \s use Unicode categories
};

struct ParseResult {
  Ast ast;
  ErrorCode error = ErrorCode::none;
  std::size_t offset = 0;
  constexpr bool ok() const { return error == ErrorCode::none; }
};

}  // namespace derivative
