#include "check.hpp"
#include "derivative/dfa.hpp"
#include "derivative/literals.hpp"
#include "derivative/regex.hpp"

using namespace derivative;

static std::string found(std::string_view p, std::string_view t, Semantics s = Semantics::leftmost_first) {
  Regex re(p, {.semantics = s});
  const auto m = re.find(t);
  return m ? std::string(t.substr(m->begin, m->end - m->begin)) : "<none>";
}
static std::string group(std::string_view p, std::string_view t, std::size_t g) {
  Regex re(p);
  const auto c = re.captures(t);
  if (!c || !(*c)[g]) return "<none>";
  return std::string(t.substr((*c)[g]->begin, (*c)[g]->end - (*c)[g]->begin));
}
static ErrorCode error(std::string_view p) { return parse(p).error; }
static bool full(std::string_view p, std::string_view t) { return Regex(p).full_match(t); }

int main() {
  const auto longest = Semantics::leftmost_longest;
  // Priority versus length.
  EQ(found("a|ab", "ab"), "a");
  EQ(found("a|ab", "ab", longest), "ab");
  EQ(found("(a|ab)(c|bcd)", "abcd"), "abcd");
  EQ(found("a*?", "aaa"), "");
  EQ(found("a+?", "aaa"), "a");
  EQ(found("a+?b", "aaab"), "aaab");
  EQ(found("x*", "aaa"), "");
  EQ(found("samwise|sam", "samwise"), "samwise");
  EQ(found("sam|samwise", "samwise"), "sam");
  EQ(found("sam|samwise", "samwise", longest), "samwise");
  EQ(found("abcd|c", "abcd"), "abcd");
  EQ(found("a{2,3}", "aaaa"), "aaa");
  EQ(found("a{2,3}?", "aaaa"), "aa");
  EQ(found("a{,3}", "a{,3}"), "a{,3}");
  // Classes, flags, Unicode.
  EQ(found("[[:alpha:]]+", "12ab3"), "ab");
  EQ(found("[a-z&&[^aeiou]]+", "aeixyz"), "xyz");
  EQ(found("(?i)straSSe", "STRASSE"), "STRASSE");
  EQ(found("(?i)[k]", "K"), "K");  // Kelvin sign
  EQ(found("(?i)σ", "ς"), "ς");
  EQ(found("\\p{Lu}\\p{Ll}+", "été Été"), "Été");
  EQ(found("\\p{Nd}+", "x٣٤"), "٣٤");
  EQ(found("(?u)\\w+", "¡señor!"), "señor");
  EQ(found("\\w+", "¡señor!"), "se");
  EQ(found(".", "日本"), "日");
  EQ(found("\\x{1F600}", "a\U0001F600"), "\U0001F600");
  EQ(found("(?x) a b # comment\n c", "abc"), "abc");
  EQ(found("(?s).+", "a\nb"), "a\nb");
  EQ(found(".+", "a\nb"), "a");
  EQ(found("[]a]+", "]a"), "]a");
  // Anchors and boundaries.
  EQ(found("^b", "a\nb"), "<none>");
  EQ(found("(?m)^b$", "a\nb\nc"), "b");
  EQ(found("\\bfoo\\b", "afoo foo"), "foo");
  EQ(Regex("\\bfoo\\b").find("afoo foo")->begin, 5u);
  EQ(Regex("\\B").find("ab")->begin, 1u);
  EQ(Regex("$").find("é")->begin, 2u);
  // Captures.
  EQ(group("(a+)(b+)", "xaabb", 1), "aa");
  EQ(group("(a|(b))+", "ab", 2), "b");
  EQ(group("(?P<year>\\d{4})-(?<m>\\d\\d)", "on 2026-11-30", 2), "11");
  EQ(*Regex("(?P<year>\\d{4})-(?<m>\\d\\d)").group_index("m"), 2);
  EQ(group("(a)|b", "b", 1), "<none>");
  EQ(group("(.*?)(b*)c", "aabbc", 2), "bb");
  CHECK(Regex("(\\d+)-(\\d+)").is_one_pass());
  CHECK(!Regex("(a*)(a*)").is_one_pass());
  // Intersection and complement.
  CHECK(full("(?~.*foo.*)", "bar"));
  CHECK(!full("(?~.*foo.*)", "a foo b"));
  CHECK(full(".*[0-9].*&&.*[a-z].*&&.{4,}", "ab12"));
  CHECK(!full(".*[0-9].*&&.*[a-z].*&&.{4,}", "abcd"));
  CHECK(full("(?~)", "a") && !full("(?~)", ""));
  CHECK(!full("(?~a)", "\xFF"));  // complement ranges over valid UTF-8
  EQ(found("\\w+&&(?~.*b.*)", "bbaacb"), "aac");
  // Atomic and possessive, where they are redundant.
  EQ(found("a++b", "aaab"), "aaab");
  EQ(found("\"[^\"]*+\"", "x\"yy\""), "\"yy\"");
  EQ(found("(?>foo|bar)x", "barx"), "barx");
  EQ(error("a*+a"), ErrorCode::atomic_not_regular);
  EQ(error("(?>a|ab)c"), ErrorCode::atomic_not_regular);
  EQ(error("a++\\B"), ErrorCode::atomic_not_regular);
  EQ(error("(?:a++)*"), ErrorCode::atomic_not_regular);
  // Diagnostics.
  EQ(error("(a"), ErrorCode::unbalanced_parenthesis);
  EQ(error("a)"), ErrorCode::unbalanced_parenthesis);
  EQ(error("[a"), ErrorCode::unterminated_class);
  EQ(error("[b-a]"), ErrorCode::bad_class_range);
  EQ(error("a**"), ErrorCode::nested_repeat);
  EQ(error("*a"), ErrorCode::nothing_to_repeat);
  EQ(error("a{3,2}"), ErrorCode::bad_repeat_range);
  EQ(error("a{1001}"), ErrorCode::repeat_too_large);
  EQ(error("(?=a)"), ErrorCode::lookaround_not_regular);
  EQ(error("(a)\\1"), ErrorCode::backreference_not_regular);
  EQ(error("\\p{Zzz}"), ErrorCode::bad_property);
  EQ(error("\\q"), ErrorCode::bad_escape);
  EQ(error("(?<a>x)(?<a>y)"), ErrorCode::duplicate_group_name);
  EQ(error("\xFF"), ErrorCode::invalid_utf8);
  EQ(parse("abc(").offset, 3u);
  EQ(error(std::string(300, '(') + std::string(300, ')')), ErrorCode::nesting_too_deep);
  bool threw = false;
  try { Regex("((a{1000}){1000}){1000}"); } catch (const SyntaxError& e) { threw = e.code == ErrorCode::pattern_too_large; }
  CHECK(threw);
  // find_all.
  EQ(Regex("a*").find_all("baac").size(), 3u);  // "", "aa", and the end
  EQ(Regex("").find_all("日é").size(), 3u);      // only at code point boundaries
  EQ(Regex("\\d+").find_all("1 22 333").size(), 3u);
  EQ(Regex("\\w+&&(?~b)").find_all("a b cc b").size(), 2u);
  // Invalid text: classes match only valid sequences.
  EQ(found(".+", "\xFF\xFE" "ab"), "ab");
  // UTF-8 splitting is exact over the whole code space.
  for (std::string_view p : {"[^a]", "\\p{L}", "\\P{L}", "[\\x{7ff}-\\x{10000}]"}) {
    const Ast ast = parse(p).ast;
    const CodeSet& set = ast.nodes[ast.root].set;
    const auto seqs = utf8_sequences(set);
    std::uint64_t total = 0;
    for (const auto& s : seqs) {
      std::uint64_t n = 1;
      for (int i = 0; i < s.n; ++i) n *= static_cast<std::uint64_t>(s.hi[i] - s.lo[i] + 1);
      total += n;
    }
    EQ(total, set.count());
  }
  // Hopcroft: textbook sizes. (a|b)*a(a|b){n} needs exactly 2^(n+1) states plus
  // a dead state for bytes other than a and b.
  for (unsigned n = 0; n < 7; ++n) {
    RxArena arena;
    const Ast ast = parse("(a|b)*a(a|b){" + std::to_string(n) + "}").ast;
    const auto r = build_dfa(arena, Lowering(ast, arena, false).run(), 100000);
    EQ(minimise(r.dfa).size(), (std::size_t{2} << n) + 1);
  }
  {  // Binary numbers divisible by three: three states and a dead one.
    RxArena arena;
    const Ast ast = parse("(0|1(01*0)*1)*").ast;
    const Dfa d = minimise(build_dfa(arena, Lowering(ast, arena, false).run(), 1000).dfa);
    EQ(d.size(), 4u);
    for (unsigned v = 0; v < 2000; ++v) {
      std::string s;
      for (unsigned x = v; x; x /= 2) s.insert(s.begin(), static_cast<char>('0' + x % 2));
      EQ(d.matches(s), v % 3 == 0);
    }
  }
  // Literal engines agree with a naive search.
  std::srand(7);
  for (int round = 0; round < 4000; ++round) {
    LiteralSet set;
    const int words = 1 + std::rand() % (round % 3 == 0 ? 60 : 8);
    for (int i = 0; i < words; ++i) {
      std::string w;
      for (int n = 1 + std::rand() % 5; n-- > 0;) w += static_cast<char>('a' + std::rand() % 3);
      set.words.push_back(w);
    }
    std::string text;
    for (int n = std::rand() % 80; n-- > 0;) text += "abcd"[std::rand() % 4];
    for (bool lng : {false, true}) {
      std::size_t at = npos, len = 0;
      for (std::size_t i = 0; i < text.size() && at == npos; ++i)
        for (const auto& w : set.words)
          if (text.compare(i, w.size(), w) == 0 && (at == npos || (lng && w.size() > len))) {
            at = i;
            len = w.size();
          }
      const auto a = Prefilter(set).find(text, 0, lng);
      const auto b = AhoCorasick(set.words).find(text, 0, lng);
      EQ(a ? a->begin : npos, at);
      EQ(b ? b->begin : npos, at);
      EQ(a ? a->end - a->begin : 0, len);
      EQ(b ? b->end - b->begin : 0, len);
    }
  }
  return check::finish();
}
