// Throughput on a synthetic log, against std::regex. `bench --write FILE [MB]`
// writes the same log to a file for bench/grep.py.
#include <ctime>
#include <cstdio>
#include <cstring>
#include <random>
#include <regex>

#include "derivative/regex.hpp"

using namespace derivative;

static std::string make_log(std::size_t bytes) {
  static const char* words[] = {"request", "handled", "in", "cache", "miss", "user", "session", "timeout", "connection",
                                "from", "to", "closed", "opened", "worker", "queue", "depth", "retry", "naïve", "ok", "the"};
  static const char* levels[] = {"INFO", "INFO", "INFO", "DEBUG", "WARN", "ERROR"};
  std::mt19937 rng(42);
  std::string s;
  s.reserve(bytes + 200);
  while (s.size() < bytes) {
    char head[96];
    std::snprintf(head, sizeof head, "2026-%02u-%02u %02u:%02u:%02u %s [%u] ", rng() % 12 + 1, rng() % 28 + 1, rng() % 24,
                  rng() % 60, rng() % 60, levels[rng() % 6], rng() % 1000);
    s += head;
    for (unsigned n = 4 + rng() % 12; n-- > 0;) s += words[rng() % 20], s += ' ';
    if (rng() % 10 == 0) s += "addr=10." + std::to_string(rng() % 256) + "." + std::to_string(rng() % 256) + ".7 ";
    if (rng() % 200 == 0) s += "mail ada" + std::to_string(rng() % 99) + "@example.org ";
    if (rng() % 5000 == 0) s += "kernel panic ";
    s += '\n';
  }
  return s;
}

template <class F>
static double seconds(int reps, F&& f) {
  double best = 1e300;
  for (int i = 0; i < reps; ++i) {
    const std::clock_t t0 = std::clock();
    f();
    best = std::min(best, static_cast<double>(std::clock() - t0) / CLOCKS_PER_SEC);
  }
  return best;
}

int main(int argc, char** argv) {
  if (argc > 2 && !std::strcmp(argv[1], "--write")) {
    const std::string log = make_log(static_cast<std::size_t>(argc > 3 ? std::atoi(argv[3]) : 64) << 20);
    std::FILE* f = std::fopen(argv[2], "wb");
    if (!f) return 1;
    std::fwrite(log.data(), 1, log.size(), f);
    std::fclose(f);
    return 0;
  }
  const std::string big = make_log(8 << 20);
  const std::string small = big.substr(0, 512 << 10);
  const char* patterns[] = {"kernel panic", "ERROR|WARN|panic", "[0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+",
                            "[a-z0-9]+@[a-z]+\\.org", "ERROR .* timeout", "(worker|queue) (depth|retry) ok",
                            "[a-z]+ing", "\\w+\\s+\\w+\\s+closed"};
  std::printf("MB per second of processor time, all matches, best of 3. std::regex and Pike run on 512 KB, the rest on 8 MB.\n\n");
  std::printf("%-34s %9s %9s %9s %9s %9s %9s\n", "pattern", "matches", "auto", "no-filter", "glushkov", "pike", "std");
  for (const char* p : patterns) {
    Regex re(p), longest(p, {.semantics = Semantics::leftmost_longest});
    std::size_t count = 0;
    const double mb = static_cast<double>(big.size()) / 1e6, smb = static_cast<double>(small.size()) / 1e6;
    const auto walk = [](Regex& r, Backend b, const std::string& t) {
      std::size_t n = 0;
      for (std::size_t at = 0; at <= t.size();) {
        const auto m = r.find_with(b, t, at);
        if (!m) break;
        ++n;
        at = m->end > m->begin ? m->end : m->end + 1;
      }
      return n;
    };
    std::size_t plain = 0, pike_count = 0, std_count = 0;
    const double a = seconds(3, [&] { count = walk(re, Backend::automatic, big); });
    const double d = seconds(3, [&] { plain = walk(re, Backend::nfa_dfa, big); });
    const double k = seconds(1, [&] { pike_count = walk(re, Backend::pike, small); });
    const std::regex theirs(p, std::regex::ECMAScript | std::regex::optimize);
    const double s = seconds(1, [&] {
      std_count = static_cast<std::size_t>(std::distance(std::cregex_iterator(small.data(), small.data() + small.size(), theirs), std::cregex_iterator()));
    });
    // Glushkov answers one search with two full scans, so it is timed on lines.
    double g = 0;
    if (longest.supports(Backend::glushkov)) {
      volatile std::size_t sink = 0;
      g = seconds(1, [&] {
        for (std::size_t at = 0; at < small.size();) {
          const std::size_t e = std::min(small.find('\n', at), small.size());
          if (longest.find_with(Backend::glushkov, std::string_view(small).substr(at, e - at))) sink = sink + 1;
          at = e + 1;
        }
      });
    }
    std::printf("%-34s %9zu %9.0f %9.0f %9.0f %9.1f %9.1f%s\n", p, count, mb / a, mb / d, g > 0 ? smb / g : 0.0, smb / k,
                smb / s, plain != count || pike_count != std_count ? "  COUNTS DIFFER" : "");
  }
  std::printf("\nCatastrophic pattern (a*)*b on n letters a, seconds\n%8s %14s %14s\n", "n", "derivative", "std::regex");
  for (int n : {10, 16, 20, 24}) {
    const std::string t(static_cast<std::size_t>(n), 'a');
    Regex re("(a*)*b");
    const double ours = seconds(3, [&] { (void)re.find(t); });
    const std::regex theirs("(a*)*b");
    std::string note;
    const double s = seconds(1, [&] {
      try {
        (void)std::regex_search(t, theirs);
      } catch (const std::regex_error&) {
        note = " (gave up: complexity error)";
      }
    });
    std::printf("%8d %14.8f %14.6f%s\n", n, ours, s, note.c_str());
  }
  const std::string huge(10'000'000, 'a');
  Regex re("(a*)*b");
  std::printf("%8zu %14.8f %14s\n", huge.size(), seconds(3, [&] { (void)re.find(huge); }), "-");
}
