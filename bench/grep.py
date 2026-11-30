#!/usr/bin/env python3
"""Times dgrep and the system grep on the same file: grep.py DGREP BENCH [MB]."""
import os, platform, resource, shutil, subprocess, sys, tempfile

dgrep, bench = sys.argv[1], sys.argv[2]
mb = sys.argv[3] if len(sys.argv) > 3 else "16"
grep = shutil.which("grep", path="/usr/bin:/bin")
print(subprocess.run([grep, "--version"], capture_output=True, text=True).stdout.splitlines()[0], platform.machine())
PATTERNS = ["kernel panic", "ERROR|WARN|panic", r"[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+", "[a-z0-9]+@[a-z]+\\.org",
            "ERROR .* timeout", "(worker|queue) (depth|retry) ok", "[a-z]+ing", "(a*)*q"]

def cpu():
    u = resource.getrusage(resource.RUSAGE_CHILDREN)
    return u.ru_utime + u.ru_stime

def best(cmd, env):
    t = []
    for _ in range(3):
        a = cpu()
        out = subprocess.run(cmd, capture_output=True, text=True, env=env).stdout
        t.append(cpu() - a)
    return min(t), out.strip()

with tempfile.TemporaryDirectory() as d:
    log = os.path.join(d, "log.txt")
    subprocess.run([bench, "--write", log, mb], check=True)
    print(f"{'pattern':34} {'lines':>8} {'dgrep -j1':>10} {'grep -E C':>10} {'grep -E utf8':>12}  processor seconds, best of 3")
    for p in PATTERNS:
        a, x = best([dgrep, "-c", "-j1", p, log], dict(os.environ))
        b, y = best([grep, "-Ec", p, log], {**os.environ, "LC_ALL": "C"})
        c, z = best([grep, "-Ec", p, log], {**os.environ, "LC_ALL": "en_US.UTF-8"})
        print(f"{p:34} {x:>8} {a:10.3f} {b:10.3f} {c:12.3f}" + ("" if x == y == z else f"  COUNTS DIFFER {y} {z}"), flush=True)
