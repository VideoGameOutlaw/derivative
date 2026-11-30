// Pathological patterns: time must grow in proportion to the text.
#include <ctime>

#include "check.hpp"
#include "derivative/regex.hpp"

using namespace derivative;
// Processor time, so that a busy machine does not look like a slow algorithm.
static double cpu_ns() { return static_cast<double>(std::clock()) * 1e9 / CLOCKS_PER_SEC; }

int main() {
  struct Case {
    const char* pattern;
    std::string unit;
    std::string tail;
  };
  const Case cases[] = {
      {"(a*)*b", "a", ""},         {"(a|a)*b", "a", ""},         {"(a|aa)+$", "a", "!"},
      {"(x+x+)+y", "x", ""},       {"^(([a-z])+.)+[A-Z]([a-z])+$", "a", ""}, {"(.*)*.*=.*", "x", ""},
      {"(a?){30}a{30}b", "a", ""}, {"(?:a|b|ab)*c", "ab", ""},
  };
  const Backend engines[] = {Backend::pike, Backend::backtrack, Backend::nfa_dfa, Backend::antimirov,
                             Backend::brzozowski, Backend::glushkov};
  std::printf("%-30s %-11s %12s %12s %8s\n", "pattern", "engine", "ns/B (n)", "ns/B (8n)", "ratio");
  for (const auto& c : cases) {
    Regex re(c.pattern, {.semantics = Semantics::leftmost_longest});
    for (Backend b : engines) {
      if (!re.supports(b)) continue;
      const bool slow = b == Backend::pike || b == Backend::backtrack;
      const std::size_t n = slow ? 4000 : 400000;
      double per[2];
      for (int k = 0; k < 2; ++k) {
        std::string text;
        while (text.size() < (k ? 8 * n : n)) text += c.unit;
        text += c.tail;
        Regex fresh(c.pattern, {.semantics = Semantics::leftmost_longest});
        fresh.supports(b);
        (void)fresh.find_with(b, c.unit);  // build states first
        double best = 1e300;
        for (int rep = 0; rep < 5; ++rep) {
          const double t0 = cpu_ns();
          const auto m = fresh.find_with(b, text);
          const double ns = cpu_ns() - t0;
          best = std::min(best, ns / static_cast<double>(text.size()));
          if (c.tail.empty() || c.pattern[0] == '^') CHECK(!m);
        }
        per[k] = best;
      }
      std::printf("%-30s %-11s %12.2f %12.2f %8.2f\n", c.pattern, std::string(name(b)).c_str(), per[0], per[1], per[1] / per[0]);
      CHECK(per[1] < 4.0 * per[0] + 2.0);  // quadratic time would give 8
    }
  }
  return check::finish();
}
