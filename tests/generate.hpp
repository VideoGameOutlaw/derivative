// Random patterns and texts over a small alphabet, where collisions are common.
#pragma once
#include <random>
#include <string>

struct Generator {
  std::mt19937_64 rng;
  bool looks = true, extended = false, lazy = true, nullable_loops = true, captures = true, unicode = true;

  explicit Generator(std::uint64_t seed) : rng(seed) {}
  unsigned pick(unsigned n) { return static_cast<unsigned>(rng() % n); }

  std::string atom() {
    static const char* plain[] = {"a", "b", "c", "a", "b", "ab", "[ab]", "[^a]", ".", "[a-c]", "x", "\\w", "\\s"};
    static const char* wide[] = {"é", "[é-ü]", "日", "[^日]", "\\pL"};
    if (unicode && pick(10) == 0) return wide[pick(5)];
    return plain[pick(13)];
  }
  std::string look() {
    static const char* l[] = {"^", "$", "\\b", "\\B", "(?m:^)", "(?m:$)", "\\A", "\\z"};
    return l[pick(8)];
  }
  // `consuming` asks for a pattern that cannot match the empty string.
  std::string pattern(int depth, bool consuming = false) {
    if (depth <= 0) return atom();
    switch (pick(extended ? 12 : 9)) {
      case 0: return atom();
      case 1:
      case 2: return pattern(depth - 1, consuming) + pattern(depth - 1);
      case 3: return group(pattern(depth - 1, consuming) + "|" + pattern(depth - 1, consuming));
      case 4:
        if (looks && !consuming && pick(3) == 0) return look();
        if (!consuming && pick(4) == 0) return group("|" + pattern(depth - 1));
        return atom() + pattern(depth - 1);
      case 5:
      case 6:
      case 7: {
        static const char* loops[] = {"*", "+", "?", "{2}", "{1,2}", "{0,3}", "{2,}", "+"};
        std::string q = consuming ? (pick(2) ? "+" : "{2}") : loops[pick(8)];
        if (lazy && pick(3) == 0) q += "?";
        return group(pattern(depth - 1, consuming || !nullable_loops)) + q;
      }
      case 8: return group(pattern(depth - 1, consuming));
      case 9: return "(?:" + pattern(depth - 1) + "&&" + pattern(depth - 1) + ")";
      case 10: return "(?~" + pattern(depth - 1) + ")";
      default: return "(?:.*" + atom() + ".*&&" + pattern(depth - 1) + ")";
    }
  }
  std::string group(const std::string& s) { return (captures && pick(2) ? "(" : "(?:") + s + ")"; }
  std::string text(unsigned max) {
    static const char* t[] = {"a", "b", "c", "a", "b", "x", " ", "\n", "é", "日"};
    std::string s;
    for (unsigned n = pick(max + 1); n-- > 0;) s += t[pick(unicode ? 10 : 8)];
    return s;
  }
};
