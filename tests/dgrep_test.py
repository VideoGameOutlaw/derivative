#!/usr/bin/env python3
"""End-to-end checks of dgrep against a Python model of line search."""
import os, random, re, subprocess, sys, tempfile

dgrep = os.path.abspath(sys.argv[1])
failures = 0

def run(*args, cwd=None, stdin=None):
    p = subprocess.run([dgrep, *args], capture_output=True, cwd=cwd, input=stdin)
    return p.returncode, p.stdout.decode()

def expect(what, got, want):
    global failures
    if got != want:
        failures += 1
        print(f"{what}: got {got!r}, want {want!r}")

with tempfile.TemporaryDirectory() as d:
    rng = random.Random(4)
    words = ["alpha", "beta", "error: 12", "Error: 7", "été", "x=1", "", "warn  9"]
    files = {}
    for i in range(40):
        sub = os.path.join(d, f"s{i % 3}")
        os.makedirs(sub, exist_ok=True)
        lines = [" ".join(rng.choices(words, k=rng.randrange(4))) for _ in range(rng.randrange(60))]
        path = os.path.join(sub, f"f{i:02}.txt")
        files[f"./s{i % 3}/f{i:02}.txt"] = lines
        with open(path, "w") as f:
            f.write("\n".join(lines) + ("\n" if lines and i % 2 else ""))
        if lines and i % 2 == 0 and lines[-1] == "":
            lines.pop()  # no newline follows, so the empty tail is not a line
    os.makedirs(os.path.join(d, ".hidden"))
    open(os.path.join(d, ".hidden", "h.txt"), "w").write("alpha\n")
    for pattern in ["alpha", "error: \\d+", "a(l|t)", "^beta$", "\\b7", "é", "[^a-z ]+", "(a*)*x", "alpha|beta|été"]:
        rx = re.compile(pattern.replace("$", r"\Z"), re.ASCII)
        want = "".join(f"{n}:{k}:{l}\n" for n in sorted(files) for k, l in enumerate(files[n], 1) if rx.search(l))
        for jobs in ("1", "8"):
            code, out = run("-rn", "-j", jobs, pattern, ".", cwd=d)
            expect(f"search {pattern} -j{jobs}", out, want)
            expect(f"exit {pattern}", code, 0 if want else 1)
        want = "".join(f"{n}:{sum(not rx.search(l) for l in files[n])}\n" for n in sorted(files))
        expect(f"-vc {pattern}", run("-rvc", pattern, ".", cwd=d)[1], want)
    expect("color", run("--color=always", "b+", stdin=b"abba\n")[1], "a\x1b[1;34mbb\x1b[0ma\n")
    expect("only", run("-o", "\\d+", stdin=b"1 22\n333\n")[1], "1\n22\n333\n")
    expect("ignore case", run("-ic", "ERROR", stdin=b"error\nno\nError\n")[1], "2\n")
    expect("word", run("-w", "cat", stdin=b"concat\na cat\n")[1], "a cat\n")
    expect("line", run("-x", "cat", stdin=b"cats\ncat\n")[1], "cat\n")
    expect("posix", run("-o", "--posix", "a|ab", stdin=b"ab\n")[1], "ab\n")
    expect("intersection", run("-x", ".*\\d.*&&(?~.*x.*)", stdin=b"a1\nx1\nab\n")[1], "a1\n")
    expect("binary", run("a", stdin=b"a\0b\n")[1], "Binary file (standard input) matches\n")
    expect("bad pattern", run("a(")[0], 2)
    expect("missing file", run("a", "/nonexistent/file")[0], 2)
print("dgrep:", "ok" if failures == 0 else f"{failures} failures")
sys.exit(failures != 0)
