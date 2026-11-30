#!/usr/bin/env python3
"""Compares spans and captures with Python's re on a shared subset.

Not compared: loops whose body can match the empty string (the two engines
document different rules for captures there), `$` before a final newline
(Python's \\Z is used), Unicode \\w (re.ASCII is set), and extended operators.
"""
import random, re, subprocess, sys, warnings

tool, rounds = sys.argv[1], int(sys.argv[2])
seed = int(sys.argv[3]) if len(sys.argv) > 3 else 1
rng = random.Random(seed)
warnings.simplefilter("ignore")
ATOMS = ["a", "b", "c", "ab", "[ab]", "[^a]", ".", "[a-c]", "x", r"\w", r"\s", r"\d", "é", "[é-ü]", "日", r"\W", "B"]
POSSESSIVE = sys.version_info >= (3, 11)
LOOKS = ["^", "$", r"\b", r"\B", "(?m:^)"]

def gen(depth, solid):
    """Returns (pattern, can be empty). solid asks for one that cannot."""
    if depth == 0:
        return rng.choice(ATOMS), False
    k = rng.randrange(8)
    if k == 0 and not solid:
        return rng.choice(LOOKS), True
    if k <= 2:
        a, x = gen(depth - 1, solid)
        b, y = gen(depth - 1, False)
        return a + b, x and y
    if k <= 4:
        a, x = gen(depth - 1, solid)
        b, y = gen(depth - 1, solid)
        return group(f"{a}|{b}"), x or y
    if k <= 6:
        a, _ = gen(depth - 1, True)
        q = rng.choice(["+", "{2}", "{1,3}"] if solid else ["*", "+", "?", "{2}", "{0,2}", "{1,}"])
        lazy = rng.choice(["", "", "", "?", "?", "+"] if POSSESSIVE else ["", "", "?"])
        return group(a) + q + lazy, q in ("*", "?", "{0,2}")
    a, x = gen(depth - 1, solid)
    if POSSESSIVE and rng.random() < .3:
        return f"(?>{a})", x
    return group(a), x

def group(s):
    return ("(" if rng.random() < .5 else "(?:") + s + ")"

def text():
    return "".join(rng.choice(["a", "b", "c", "a", "b", "x", " ", "\n", "é", "日", "1", "B"]) for _ in range(rng.randrange(14)))

cases, lines = [], []
while len(cases) < rounds:
    p, _ = gen(rng.randrange(1, 5), False)
    flags = rng.choice(["", "", "i", "s"])
    try:
        rx = re.compile(p.replace("$", r"\Z"), re.ASCII | (re.I if "i" in flags else 0) | (re.S if "s" in flags else 0))
    except re.error as e:
        sys.exit(f"python rejects {p}: {e}")
    for _ in range(8):
        t = text()
        cases.append((p, flags, t, rx))
        lines.append(f"{flags}\t{p.encode().hex()}\t{t.encode().hex()}\n")
out = subprocess.run([tool, "find"], input="".join(lines), capture_output=True, text=True, check=True).stdout.splitlines()
assert len(out) == len(cases)
bad = skipped = hits = atomic = refused = 0
for (p, flags, t, rx), got in zip(cases, out):
    # re.ASCII with re.I folds only ASCII letters; ours folds é as well.
    if "i" in flags and not (p + t).isascii():
        skipped += 1
        continue
    if "atomic group" in got:  # would change the language, so it is refused
        refused += 1
        continue
    atomic += "(?>" in p or any(q + "+" in p for q in "*+?}")
    m = rx.search(t)
    if m is None:
        want = "none"
    else:
        hits += 1
        at = lambda i: -1 if i < 0 else len(t[:i].encode())
        want = " ".join(f"{at(m.start(g))} {at(m.end(g))}" for g in range(rx.groups + 1))
    if want != got:
        bad += 1
        if bad <= 10:
            print(f"pattern {p!r} flags {flags!r} text {t!r}: python {want}, derivative {got}")
print(f"{len(cases) - skipped - refused} searches compared with Python {sys.version.split()[0]}, {hits} matches, {atomic} with atomic groups ({refused} refused), {bad} differences")
sys.exit(bad != 0)
