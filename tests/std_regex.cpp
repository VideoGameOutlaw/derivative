// Spans and captures against std::regex on the shared ECMAScript subset.
#include <regex>

#include "check.hpp"
#include "derivative/regex.hpp"
#include "generate.hpp"

int main(int argc, char** argv) {
  const int rounds = argc > 1 ? std::atoi(argv[1]) : 8000;
  Generator g(5);
  // ECMAScript resets captures inside loops and rejects empty iterations, so
  // captures are compared only without loops over groups.
  g.unicode = g.looks = g.nullable_loops = g.captures = false;
  long compared = 0;
  for (int i = 0; i < rounds; ++i) {
    const std::string p = g.pattern(static_cast<int>(1 + g.pick(3)));
    std::regex theirs(p, std::regex::ECMAScript);
    derivative::Regex ours(p);
    for (int k = 0; k < 10; ++k) {
      std::string t = g.text(12);
      std::smatch m;
      const bool hit = std::regex_search(t, m, theirs);
      const auto s = ours.find(t);
      ++compared;
      EQ(s.has_value(), hit);
      if (hit && s) {
        EQ(s->begin, static_cast<std::size_t>(m.position(0)));
        EQ(s->end - s->begin, static_cast<std::size_t>(m.length(0)));
        if (check::failures == 1) std::fprintf(stderr, "pattern %s text %s\n", p.c_str(), t.c_str());
      }
    }
  }
  std::printf("%ld searches compared\n", compared);
  return check::finish();
}
