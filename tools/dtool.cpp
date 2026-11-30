// Small utility around the library.
//   dtool find                 lines "flags<TAB>hex pattern<TAB>hex text" on stdin
//   dtool compare A B          equivalence and inclusion with counterexamples
//   dtool explain PATTERN      which strategy a search uses
//   dtool corpus SEED COUNT    JSON corpus for the TypeScript tests
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>

#include "../tests/generate.hpp"
#include "derivative/dfa.hpp"
#include "derivative/equivalence.hpp"
#include "derivative/regex.hpp"

using namespace derivative;

static std::string unhex(const std::string& h) {
  std::string s;
  for (std::size_t i = 0; i + 1 < h.size(); i += 2)
    s.push_back(static_cast<char>(std::stoi(h.substr(i, 2), nullptr, 16)));
  return s;
}

static int find_lines() {
  std::string line;
  std::map<std::string, std::unique_ptr<Regex>> cache;
  while (std::getline(std::cin, line)) {
    const auto a = line.find('\t'), b = line.find('\t', a + 1);
    const std::string key = line.substr(0, b);
    try {
      if (cache.size() > 64) cache.clear();
      auto& re = cache[key];
      if (!re) {
        Options o;
        for (char c : line.substr(0, a)) {
          if (c == 'i') o.syntax.ignore_case = true;
          if (c == 'm') o.syntax.multi_line = true;
          if (c == 's') o.syntax.dot_all = true;
          if (c == 'L') o.semantics = Semantics::leftmost_longest;
        }
        re = std::make_unique<Regex>(unhex(line.substr(a + 1, b - a - 1)), o);
      }
      const auto c = re->captures(unhex(line.substr(b + 1)));
      if (!c) std::cout << "none";
      else
        for (std::size_t i = 0; i < c->slots.size(); ++i)
          std::cout << (i ? " " : "") << (c->slots[i] == npos ? -1 : static_cast<long>(c->slots[i]));
    } catch (const SyntaxError& e) {
      cache.erase(key);
      std::cout << "error " << e.what();
    }
    std::cout << '\n';
  }
  return 0;
}

static std::string quote(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n') out += "\\n";
    else out += c;
  }
  return out + "\"";
}

static int compare(const char* a, const char* b) {
  const auto e = equivalent(a, b), ab = included(a, b), ba = included(b, a);
  const auto line = [](const char* what, const Comparison& c) {
    std::printf("%-12s %s", what, c.verdict == Verdict::holds ? "yes" : c.verdict == Verdict::fails ? "no" : "undecided");
    if (c.verdict == Verdict::fails) std::printf(", for example %s", quote(c.counterexample).c_str());
    std::printf("  (%zu pairs)\n", c.states);
  };
  line("equivalent", e);
  line("A within B", ab);
  line("B within A", ba);
  return e.verdict == Verdict::holds ? 0 : 1;
}

// Patterns use a syntax both implementations share. Each entry has texts with
// the expected whole-string answers. Pure ASCII positive patterns also carry the
// number of states of the minimal complete DFA.
static int corpus(std::uint64_t seed, int count) {
  Generator g(seed);
  g.looks = g.lazy = g.captures = false;
  std::printf("[\n");
  for (int i = 0; i < count;) {
    g.extended = i % 3 == 0;
    g.unicode = i % 4 == 1;
    const std::string p = g.pattern(static_cast<int>(1 + g.pick(4)));
    const ParseResult r = parse(p);
    if (!r.ok() || p.find("\\pL") != std::string::npos) continue;
    RxArena arena;
    const DfaResult d = build_dfa(arena, Lowering(r.ast, arena, false).run(), 400);
    if (!d.complete) continue;
    const Dfa m = minimise(d.dfa);
    bool ascii = !r.ast.has_extended;
    for (const auto& n : r.ast.nodes)
      if (n.kind == Kind::set) ascii = ascii && n.set.ranges().back().hi < 128;
    std::printf("%s{\"pattern\":%s,\"states\":%ld,\"yes\":[", i ? ",\n" : "", quote(p).c_str(), ascii ? static_cast<long>(m.size()) : -1L);
    std::vector<std::string> yes, no;
    for (int k = 0; k < 24; ++k) {
      const std::string t = g.text(7);
      auto& v = m.matches(t) ? yes : no;
      if (std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
    }
    // Random walks through the automaton reach matches that chance would miss.
    for (int k = 0; k < 12; ++k) {
      std::string t;
      std::uint32_t s = m.start;
      for (int n = 0; n < 8; ++n) {
        const char c = "abcx "[g.pick(5)];
        s = m.step(s, static_cast<std::uint8_t>(c));
        t += c;
        auto& v = m.accept[s] ? yes : no;
        if (std::find(v.begin(), v.end(), t) == v.end() && v.size() < 40) v.push_back(t);
      }
    }
    for (std::size_t k = 0; k < yes.size(); ++k) std::printf("%s%s", k ? "," : "", quote(yes[k]).c_str());
    std::printf("],\"no\":[");
    for (std::size_t k = 0; k < no.size(); ++k) std::printf("%s%s", k ? "," : "", quote(no[k]).c_str());
    std::printf("]}");
    ++i;
  }
  std::printf("\n]\n");
  return 0;
}

int main(int argc, char** argv) {
  const std::string_view cmd = argc > 1 ? argv[1] : "";
  try {
    if (cmd == "find") return find_lines();
    if (cmd == "compare" && argc == 4) return compare(argv[2], argv[3]);
    if (cmd == "corpus" && argc == 4) return corpus(std::strtoull(argv[2], nullptr, 10), std::atoi(argv[3]));
    if (cmd == "explain" && argc == 3) {
      std::printf("%s\n", Regex(argv[2]).explain().c_str());
      return 0;
    }
  } catch (const SyntaxError& e) {
    std::fprintf(stderr, "dtool: %s\n", e.what());
    return 2;
  }
  std::fprintf(stderr, "usage: dtool find | compare A B | explain PATTERN | corpus SEED COUNT\n");
  return 2;
}
