// Laws of derivatives and the equivalence checker against brute force.
#include <functional>

#include "check.hpp"
#include "derivative/dfa.hpp"
#include "derivative/equivalence.hpp"
#include "derivative/regex.hpp"
#include "generate.hpp"

using namespace derivative;

static bool accepts(RxArena& a, RxId r, std::string_view s) {
  Side side = Side::edge;
  for (char c : s) {
    const int b = static_cast<std::uint8_t>(c);
    r = a.derive(r, b, side);
    side = side_of(b);
  }
  return a.nullable(r, side, Side::edge);
}

// Language equality by walking both terms in step.
static bool same(RxArena& a, RxId x, RxId y) {
  std::vector<std::pair<RxId, RxId>> seen{{x, y}};
  const ByteClasses classes = a.byte_classes(false);
  for (std::size_t i = 0; i < seen.size() && i < 3000; ++i) {
    const auto [p, q] = seen[i];
    if (a.node(p).nullable != a.node(q).nullable) return false;
    for (int c = 0; c < classes.count; ++c) {
      const std::pair<RxId, RxId> n{a.derive(p, classes.representative[c], Side::other),
                                    a.derive(q, classes.representative[c], Side::other)};
      if (n.first != n.second && std::find(seen.begin(), seen.end(), n) == seen.end()) seen.push_back(n);
    }
  }
  return true;
}

int main(int argc, char** argv) {
  const int rounds = argc > 1 ? std::atoi(argv[1]) : 3000;
  Generator g(11);
  g.captures = g.looks = false;
  const auto some = [&] { return g.pattern(static_cast<int>(1 + g.pick(3))); };

  // Laws on hash-consed terms: both sides must become the same node.
  for (int i = 0; i < rounds; ++i) {
    RxArena a;
    const auto rx = [&] {
      while (true) {
        g.extended = g.pick(3) == 0;
        const ParseResult p = parse(some());
        if (p.ok()) return Lowering(p.ast, a, false).run();
      }
    };
    const RxId r = rx(), s = rx(), t = rx();
    EQ(a.alt(r, s), a.alt(s, r));
    EQ(a.alt(a.alt(r, s), t), a.alt(r, a.alt(s, t)));
    EQ(a.alt(r, r), r);
    EQ(a.conj(r, s), a.conj(s, r));
    EQ(a.conj(a.conj(r, s), t), a.conj(r, a.conj(s, t)));
    EQ(a.cat(a.cat(r, s), t), a.cat(r, a.cat(s, t)));
    EQ(a.neg(a.neg(r)), r);
    EQ(a.alt(r, RxArena::none_id), r);
    EQ(a.cat(r, RxArena::none_id), RxArena::none_id);
    // Derivative rules.
    for (const char c : {'a', 'b', 'x', '\n'}) {
      const auto d = [&](RxId x) { return a.derive(x, c, Side::other); };
      EQ(same(a, d(a.alt(r, s)), a.alt(d(r), d(s))), true);
      EQ(same(a, d(a.conj(r, s)), a.conj(d(r), d(s))), true);
      EQ(d(a.neg(r)), a.neg(d(r)));
      const RxId star = a.rep(r, 0, unbounded, false);
      EQ(same(a, d(star), a.cat(d(r), star)), true);
      const RxId left = a.cat(d(r), s);
      EQ(same(a, d(a.cat(r, s)), a.node(r).nullable ? a.alt(left, d(s)) : left), true);
    }
    // Language laws that are not syntactic: De Morgan, distribution, w in L(r)
    // iff the derivative by w accepts the empty string, and reversal.
    const RxId m1 = a.neg(a.alt(r, s)), m2 = a.conj(a.neg(r), a.neg(s));
    const RxId d1 = a.cat(r, a.alt(s, t)), d2 = a.alt(a.cat(r, s), a.cat(r, t));
    for (int k = 0; k < 8; ++k) {
      const std::string w = g.text(6);
      EQ(accepts(a, m1, w), accepts(a, m2, w));
      EQ(accepts(a, d1, w), accepts(a, d2, w));
      EQ(accepts(a, a.neg(r), w), !accepts(a, r, w));
    }
  }
  // Reversal, minimisation and the plain DFA keep the language.
  for (int i = 0; i < rounds / 3; ++i) {
    g.extended = g.pick(3) == 0;
    g.looks = g.pick(3) == 0;
    const ParseResult p = parse(some());
    if (!p.ok()) continue;
    RxArena a, b;
    const RxId f = Lowering(p.ast, a, false).run(), r = Lowering(p.ast, b, true).run();
    const DfaResult d = build_dfa(a, f, 3000);
    if (!d.complete) continue;
    const Dfa m = minimise(d.dfa);
    const Dfa mm = minimise(m);
    EQ(m.size() <= d.dfa.size(), true);
    EQ(mm.size(), m.size());
    EQ(mm.next == m.next, true);
    for (int k = 0; k < 30; ++k) {
      const std::string w = g.text(7), back(w.rbegin(), w.rend());
      const bool x = accepts(a, f, w);
      EQ(accepts(b, r, back), x);
      EQ(d.dfa.matches(w), x);
      EQ(m.matches(w), x);
    }
  }
  g.looks = false;
  // Equivalence and inclusion against enumeration of every string over {a,b,c}
  // up to length 6, and against the minimal automata.
  std::vector<std::string> words{""};
  for (std::size_t i = 0; words[i].size() < 6; ++i)
    for (char c : {'a', 'b', 'c'}) words.push_back(words[i] + c);
  g.unicode = false;
  long equal = 0, different = 0, inc = 0;
  for (int i = 0; i < rounds / 3; ++i) {
    g.extended = g.pick(4) == 0;
    std::string p = some(), q = some();
    if (i % 3 == 0) q = "(?:" + p + "|" + q + ")";                        // often included
    if (i % 3 == 1) q = "(?:" + p + ")(?:(?:" + p + ")*)|" + p;             // p+
    if (i % 6 == 1) p = "(?:" + p + ")+";
    if (!parse(p).ok() || !parse(q).ok()) continue;
    const Comparison e = equivalent(p, q), n = included(p, q);
    if (e.verdict == Verdict::undecided || n.verdict == Verdict::undecided) continue;
    Regex rp(p), rq(q);
    if (e.verdict == Verdict::fails) {
      ++different;
      EQ(rp.full_match(e.counterexample) != rq.full_match(e.counterexample), true);
    } else {
      ++equal;
    }
    if (n.verdict == Verdict::fails) EQ(rp.full_match(n.counterexample) && !rq.full_match(n.counterexample), true);
    else ++inc;
    for (const auto& w : words) {
      const bool x = rp.full_match(w), y = rq.full_match(w);
      if (x != y) {
        EQ(e.verdict == Verdict::fails, true);
        EQ(e.counterexample.size() <= w.size(), true);  // shortest
      }
      if (x && !y) EQ(n.verdict == Verdict::fails, true);
    }
    RxArena a;
    const RxId x = Lowering(parse(p).ast, a, false).run(), y = Lowering(parse(q).ast, a, false).run();
    const DfaResult dx = build_dfa(a, x, 5000), dy = build_dfa(a, y, 5000);
    if (!dx.complete || !dy.complete) continue;
    // Same arena, same byte classes: equal languages have identical tables.
    const Dfa mx = minimise(dx.dfa), my = minimise(dy.dfa);
    EQ(mx.next == my.next && mx.accept == my.accept, e.verdict == Verdict::holds);
  }
  // Known answers.
  EQ(equivalent("(a|b)*", "(a*b*)*").verdict == Verdict::holds, true);
  EQ(equivalent("a*a", "aa*").verdict == Verdict::holds, true);
  EQ(equivalent("(?~(?~a))", "a").verdict == Verdict::holds, true);
  EQ(equivalent("(?:x+x+)+y", "x{2,}y").verdict == Verdict::holds, true);
  EQ(equivalent("[^a]", "(?s:.)&&(?~a)").verdict == Verdict::holds, true);
  EQ(equivalent("a{3}", "aaaa").counterexample, "aaa");
  EQ(included("[0-9]+", "\\w+").verdict == Verdict::holds, true);
  EQ(included("\\w+", "[0-9]+").verdict == Verdict::fails, true);
  EQ(equivalent("\\ba", "a").verdict == Verdict::holds, true);
  EQ(equivalent("a\\b-", "a-").verdict == Verdict::holds, true);
  EQ(equivalent("a\\B-", "(?~(?s:.*))").verdict == Verdict::holds, true);
  std::printf("%ld equal, %ld different, %ld included\n", equal, different, inc);
  return check::finish();
}
