# Derivative

[Open the live demo](https://videogameoutlaw.github.io/derivative/)

Derivative is a regular expression engine in C++20 that searches in time linear in the text, compiles patterns to minimal DFAs at compile time, and comes with a browser page that draws what it does.

![The visualiser showing the derivative automaton of a pattern](docs/hero.png)

> Built by Claude Opus 5.5, published as an experiment.

## Features

- Several engines that give the same answers: a lazy DFA over the Thompson NFA, ordered partial derivatives (Antimirov), whole-expression derivatives (Brzozowski), a Pike VM, a memoised backtracker, one-pass captures and a bit-parallel Glushkov automaton.
- Leftmost-first (Perl) and leftmost-longest (POSIX) matches.
- UTF-8 patterns, classes with ranges, negation and `&&`, POSIX classes, `\p{Lu}` and the other general categories, full simple case folding, flags `i m s x u`.
- Greedy and lazy repeats, bounded repeats, captures, named groups, anchors and word boundaries.
- Intersection `A&&B` and complement `(?~A)`.
- Equivalence and inclusion of two patterns, with a shortest counterexample.
- Possessive repeats and atomic groups in the cases where they are redundant; the others are rejected with an explanation.
- `static_regex<"...">`: the compiler builds and minimises the DFA. A bad pattern is a compile error that names the problem and its offset.
- Teddy (SSSE3), rare-byte and Aho-Corasick literal search.
- `dgrep`, a recursive, parallel, coloured search tool.
- No dependencies.

## Use

```cpp
#include "derivative/regex.hpp"

derivative::Regex re(R"((?<key>\w+)=(?<value>\d+))");
if (auto m = re.captures("width=640")) {
  auto value = (*m)[*re.group_index("value")];   // Span{6, 9}
}
```

```cpp
#include "derivative/static_regex.hpp"

constexpr derivative::static_regex<"[0-9]{4}-[0-9]{2}-[0-9]{2}"> date;
static_assert(date.matches("2026-11-30"));
static_assert(date.states() == 12);
```

```
$ dgrep -rn 'ERROR .*timeout' logs
$ dgrep -x '.*[0-9].*&&(?~.*test.*)' names.txt      # has a digit, does not contain "test"
$ dtool compare '[0-9]+' '\w+'
equivalent   no, for example "a"  (3 pairs)
A within B   yes  (2 pairs)
B within A   no, for example "a"  (3 pairs)
```

Build and test:

```
cmake -S . -B build && cmake --build build -j4
ctest --test-dir build --output-on-failure
cmake -S . -B asan -DDERIVATIVE_SANITIZE=ON -DCMAKE_BUILD_TYPE=Debug      # sanitizer build
```

Link `derivative`, and also `derivative_static` for `static_regex` (it raises the compiler's constant evaluation limit). The page is in `web/`: `npm ci`, `npm run dev`, `npm test`.

## How it works

**Derivatives.** The derivative of a language by a byte `b` is the set of words `w` such that `bw` is in the language. Brzozowski showed that it can be computed on the expression itself: the derivative of `rs` is `(∂r)s`, plus `∂s` if `r` accepts the empty string; the derivative of `r*` is `(∂r)r*`; and it passes straight through union, intersection and complement. Matching is taking one derivative per byte and asking at the end whether the result accepts the empty string. Terms are hash-consed and unions are kept as sorted sets, so there are finitely many derivatives. Each distinct term is a DFA state, built when it is first reached.

**Zero-width tests.** `^`, `$`, `\b` and `\B` only look at the two neighbouring bytes. Whether a term is nullable is therefore asked in a context, and a state is a pair of a term and the kind of byte before it (text edge, newline, word, other). All engines share this rule.

**Priority.** Perl semantics need an order among alternatives, which sets lose. Partial derivatives keep it: the derivative of a term is an ordered list of ways to continue, with "stop here" as one entry. A DFA state is such a list, cut after the first entry that stops. The lazy DFA over the Thompson NFA is the same construction with program positions in place of terms.

**Empty iterations.** In Perl, a loop iteration that consumes nothing ends the loop. A plain Thompson program cannot express this, because the decision depends on whether the iteration has consumed anything. The compiler gives every construct two continuations, one for each case, and duplicates loop bodies that can be empty. This was found by the differential test: the first version of the VM and the Antimirov engine disagreed on `((((?:b){0,3}|cb))+){2,}`.

**Search.** The end of a match comes from a forward scan, its start from a reverse scan, both with DFAs. Leftmost-longest adds one anchored scan. Captures are then filled in for the known span by the one-pass automaton if the next byte always decides, else by the backtracker, which never visits a pair of instruction and position twice, else by the Pike VM. When the cache of DFA states is full it is dropped and rebuilt.

**UTF-8.** Classes of code points are split into sequences of byte ranges, so automata run on bytes. Complement means complement among strings of code points.

**Compile time.** The parser, the term arena, the DFA construction and Hopcroft's algorithm are `constexpr`. `static_regex` runs them in the compiler and keeps only the tables. It is the same code that runs at run time.

**Equivalence.** The checker explores pairs of derivatives breadth first. The first pair where one side accepts and the other does not spells out a shortest counterexample in bytes.

**The page** does not run the C++ code. It is a separate TypeScript implementation with its own parser, derivatives, NFA, subset construction, Hopcroft and layered graph layout. A corpus written by the C++ tool keeps the two honest.

![The page on a phone](docs/mobile.png)

## Verification

Measured on one machine (Intel Xeon E5-1680 v2, macOS 15, Apple clang 17):

| Test | Result |
| --- | --- |
| Differential fuzz over all engines, 6 seeds | 3,000,000 cases, 150,000 patterns, 39,884,574 comparisons, 0 differences |
| Python 3.14 `re`, spans and captures | 28,586 searches, 3,578 of them with atomic groups, 0 differences |
| `std::regex` (libc++), spans | 40,000 searches, 0 differences |
| Derivative laws, reversal, minimisation, equivalence against enumeration of all words up to length 6 | 247,309 checks |
| TypeScript against the C++ corpus | 600 patterns, 26,625 texts, 334 minimal automaton sizes |
| Static DFAs against the run-time engine | 240,000 checks |

`ctest` runs a shorter version of these, the `dgrep` tests, the compile-error test and the linear-time test, which times pathological patterns such as `(a*)*b` at two sizes and fails if the cost per byte grows. The suite also passes under AddressSanitizer and UndefinedBehaviorSanitizer, with a shorter fuzz run of 20,000 cases and without the timing test.

## Benchmarks

The machine was heavily loaded by other work, so these are processor times, not wall times, and they are noisy. The text is a synthetic log (`bench/bench.cpp`). MB per second over all matches; "no filter" is the lazy DFA without literal search, and Glushkov is timed line by line.

```
pattern                              matches      auto no-filter  glushkov      pike       std
kernel panic                              10      2666       444       133      14.1       4.9
ERROR|WARN|panic                       30140      1014       380       130       7.0       1.2
[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+          9145       416       413       127      12.0       1.3
[a-z0-9]+@[a-z]+\.org                    445       442       439       137       8.4       0.5
ERROR .* timeout                        5626      1282       386       125      12.3       2.2
(worker|queue) (depth|retry) ok          379       700       436       133       7.3       0.9
[a-z]+ing                                  0       443       441       134       9.3       0.6
\w+\s+\w+\s+closed                     29979       350       358       119       4.9       0.3
```

`(a*)*b` on ten million letters `a` took 0.023 s. `std::regex` in libc++ gives up with a complexity error at 16 letters.

Counting matching lines in a 16 MB log, processor seconds, against the system `grep -E`:

```
grep (BSD grep, GNU compatible) 2.6.0-FreeBSD x86_64
pattern                               lines  dgrep -j1  grep -E C grep -E utf8  processor seconds, best of 3
kernel panic                             29      0.150      0.374        0.443
ERROR|WARN|panic                      60715      0.166      1.009        1.003
[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+        18272      0.194      2.164        1.502
[a-z0-9]+@[a-z]+\.org                   906      0.188      2.649        1.718
ERROR .* timeout                      11399      0.168      0.466        0.542
(worker|queue) (depth|retry) ok         704      0.174      0.986        0.987
[a-z]+ing                                 0      0.189      2.145        1.549
(a*)*q                               110234      0.201      0.841        0.841
```

## Limitations

- One search is linear in the text. Finding all matches can still be quadratic in unusual cases, because each search may look past the end of its match.
- Linear in the text does not mean small in the pattern. Intersection and complement can need exponentially many states; the engine throws `ResourceLimit` instead of continuing. Deeply nested loops over empty bodies, such as seventeen levels of `(...)*`, are rejected as too large.
- Patterns with intersection or complement always use leftmost-longest matches and have no inner captures. Their search reads to the end of the text.
- Leftmost-longest captures follow Perl priority inside the POSIX span, not the POSIX subexpression rules.
- `\b` is ASCII only, also with the `u` flag. `\p{...}` knows general categories, not scripts. Case folding is simple folding.
- A `Regex` must not be used by two threads at once. Build one per thread.
- `static_regex::find` does not support zero-width tests. Compile time grows quickly: the test file, with eleven patterns and several tables each, is by far the slowest file here to compile. Keep static patterns small.
- `dgrep` has no `.gitignore` support and treats every file as UTF-8. The optional Teddy search is x86-64 only; other machines use a scalar version.
- The page draws whole-text matching without anchors, and stops drawing at 70 states.
- The GitHub workflow builds with clang 18 on Ubuntu; GCC has not been tried.

## Licence

MIT. See [LICENSE](LICENSE).
