// Differential test: every engine must give the same answer on every case.
#include <cstring>

#include "check.hpp"
#include "derivative/regex.hpp"
#include "generate.hpp"

using namespace derivative;

static std::string show(const std::optional<Span>& m) {
  return m ? std::to_string(m->begin) + ".." + std::to_string(m->end) : "none";
}

int main(int argc, char** argv) {
  const long wanted = argc > 1 ? std::atol(argv[1]) : 200000;
  const std::uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
  Generator g(seed);
  long cases = 0, comparisons = 0, patterns = 0, matches = 0, glushkov = 0, onepass = 0, failures = 0;
  while (cases < wanted && failures < 10) {
    g.extended = g.pick(8) == 0;
    g.looks = g.pick(3) == 0;
    const std::string p = g.pattern(2 + static_cast<int>(g.pick(3)));
    std::optional<Regex> first, longest;
    try {
      first.emplace(p);
      longest.emplace(p, Options{.semantics = Semantics::leftmost_longest});
    } catch (const SyntaxError& e) {
      if (e.code == ErrorCode::empty_class || e.code == ErrorCode::pattern_too_large) continue;
      std::fprintf(stderr, "generated an invalid pattern %s: %s\n", p.c_str(), e.what());
      return 1;
    }
    ++patterns;
    if (longest->supports(Backend::glushkov)) ++glushkov;
    if (first->is_one_pass()) ++onepass;
    for (int k = 0; k < 20; ++k) {
      ++cases;
      const std::string t = g.text(14);
      const auto report = [&](const char* what, std::string a, std::string b) {
        ++failures;
        std::fprintf(stderr, "pattern %s text \"%s\" %s: %s vs %s\n", p.c_str(), t.c_str(), what, a.c_str(), b.c_str());
      };
      if (first->ast().has_extended) {
        // One engine, so check it against itself: search versus full match of
        // every substring (only without zero-width context).
        if (first->ast().has_looks) continue;
        const auto m = first->find(t);
        std::optional<Span> brute;
        for (std::size_t i = 0; i <= t.size() && !brute; ++i)
          for (std::size_t j = t.size() + 1; j-- > i;)
            if (utf8_boundary(t, i) && first->full_match(std::string_view(t).substr(i, j - i))) {
              brute = Span{i, j};
              break;
            }
        ++comparisons;
        if (m != brute) report("extended", show(m), show(brute));
        continue;
      }
      for (Regex* re : {&*first, &*longest}) {
        const auto expected = re->find_with(Backend::pike, t);
        if (expected) ++matches;
        for (Backend b : all_backends) {
          if (!re->supports(b)) continue;
          const auto got = re->find_with(b, t);
          ++comparisons;
          if (got != expected) report(std::string(name(b)).c_str(), show(got), show(expected));
        }
        if (re->is_match(t) != expected.has_value()) report("is_match", "", "");
        if (!expected) continue;
        const auto a = re->captures_with(Backend::pike, t, *expected);
        const auto b = re->captures_with(Backend::backtrack, t, *expected);
        const auto c = re->captures(t);
        comparisons += 2;
        if (!a || !b || !c || a->slots != b->slots || a->slots != c->slots) report("captures", "", "");
      }
    }
  }
  std::printf("%ld cases, %ld patterns, %ld comparisons, %ld matches, glushkov on %ld, one-pass on %ld, failures %ld\n",
              cases, patterns, comparisons, matches, glushkov, onepass, failures);
  return failures ? 1 : 0;
}
