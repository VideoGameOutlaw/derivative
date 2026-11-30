// Most of this file is checked by the compiler.
#include "check.hpp"
#include "derivative/regex.hpp"
#include "generate.hpp"

using namespace derivative;

constexpr static_regex<"[0-9]{4}-[0-9]{2}-[0-9]{2}"> date;
static_assert(date.matches("2026-11-30"));
static_assert(!date.matches("2026-1-30"));
static_assert(date.contains("due 2026-11-30."));
static_assert(date.find("due 2026-11-30.") == Span{4, 14});
static_assert(date.states() == 12);  // eleven positions and a dead state

constexpr static_regex<"(a|ab)(c|bcd)"> longest;
static_assert(longest.find("xabcd") == Span{1, 5});

constexpr static_regex<"é+|日"> wide;
static_assert(wide.matches("éé") && wide.matches("日") && !wide.matches("é日"));

constexpr static_regex<".*[0-9].*&&.*[a-z].*&&(?~.*secret.*)"> policy;
static_assert(policy.matches("abc1") && !policy.matches("abc") && !policy.matches("secret1"));

constexpr static_regex<"(?i:get|post) /\\S*"> request;
static_assert(request.matches("Get /index") && !request.matches("put /"));

constexpr static_regex<"\\bcat\\b"> word;
static_assert(word.contains("a cat sat") && !word.contains("concatenate"));

constexpr static_regex<"(a*)*b"> evil;
static_assert(evil.states() == 3);

// The parser's diagnostics are ordinary constants.
static_assert(parse("a(b").error == ErrorCode::unbalanced_parenthesis && parse("a(b").offset == 1);

template <fixed_string P>
void against_runtime(Generator& g) {
  constexpr static_regex<P> fixed;
  Regex re(P.view(), {.semantics = Semantics::leftmost_longest});
  for (int i = 0; i < 20000; ++i) {
    const std::string t = g.text(12);
    EQ(fixed.matches(t), re.full_match(t));
    EQ(fixed.contains(t), re.is_match(t));
    EQ(fixed.find(t) == re.find(t), true);
  }
}

int main() {
  Generator g(3);
  against_runtime<"(a|b)*abb">(g);
  against_runtime<"a(b|é)+c?">(g);
  against_runtime<"(ab?|x\\s)*">(g);
  against_runtime<"[^a]b|日">(g);
  return check::finish();
}
