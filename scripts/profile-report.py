#!/usr/bin/env python3
"""profile-report.py FILE [LIBHAO] [--pid N] [--from MS] [--to MS]: adds up the lines of a measurement build (runtime/src/profile.inc)."""
import collections, os, subprocess, sys
a = sys.argv[1:]; opt = {}
while "--" in "".join(x[:2] for x in a):
    i = next(i for i, x in enumerate(a) if x.startswith("--")); opt[a[i][2:]] = a[i + 1]; del a[i:i + 2]
lib = a[1] if len(a) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "../build/profile/libhao.dylib")
rows = []; helped = {}; code = {}
for l in open(a[0], errors="replace"):
    p = l.split()
    if len(p) == 5 and p[0] == "HB": code.setdefault((p[1], p[2]), (p[3], p[4]))
    if len(p) == 6 and p[0] == "HC" and p[4].isdigit(): helped[p[1], p[2], p[3]] = (int(p[4]), p[5])      # running totals: the last one counts
    if len(p) > 4 and p[0] == "HP" and p[1].isdigit() and p[2].isdigit(): rows.append((int(p[1]), int(p[2]), p[3], p[4:]))
count = collections.Counter(r[0] for r in rows)
print("processes (pid: running samples):", " ".join("%d:%d" % x for x in count.most_common(12)))
pid = int(opt["pid"]) if "pid" in opt else None
rows = [r for r in rows if (pid is None or r[0] == pid) and int(opt.get("from", 0)) <= r[1] < int(opt.get("to", 1 << 31))]
ishex = lambda s: len(s) > 1 and all(c in '0123456789abcdef' for c in s[1:])
rows = [(p, m, t, [x for x in f if x[0] in 'jns?' or (x[0] == 'h' and ishex(x))]) for p, m, t, f in rows]; rows = [r for r in rows if r[3]]
want = sorted({f[1:] for r in rows for f in r[3] if f[0] == "h"}); name = {}
for i in range(0, len(want), 2000):
    part = want[i:i + 2000]
    got = subprocess.run(["atos", "-o", lib, "-arch", "x86_64", "-l", "0x100000000"] + [hex(0x100000000 + int(x, 16)) for x in part], capture_output=True, text=True).stdout.splitlines()
    name.update((x, g.split(" (in")[0]) for x, g in zip(part, got))
spots = {}; marks = []
kind, leaf, inc, block = (collections.Counter() for _ in range(4))
for _, _, _, fr in rows:
    f = [("hao " + name.get(x[1:], x)) if x[0] == "h" else x for x in fr]
    kind[{"h": "translator and runtime (libhao)", "j": "translated code", "s": "translated code: shared stubs", "n": "macOS libraries", "?": "unknown"}[fr[0][0]]] += 1
    leaf[f[0] if f[0][0] != "j" else "translated " + f[0][1:].split("+")[0]] += 1
    if f[0][0] == "j":
        b, _, o = f[0][1:].partition("@"); o, _, near = o.partition("~"); marks.append(near); block[b] += 1; spots.setdefault(b, collections.Counter())[int(o or "0", 16)] += 1
    for x in {x for x in f if x.startswith("hao ")}: inc[x] += 1
n = len(rows) or 1
print("samples", len(rows))
for t, c, k in (("where", kind, 9), ("innermost function", leaf, 32), ("in libhao, with everything it calls", inc, 40), ("hottest blocks", block, 25)):
    print("--", t)
    for x, v in c.most_common(k): print("%6.1f%% %6d  %s" % (100 * v / n, v, x[:130]))
ops = collections.Counter(); ex = {}
for (p, d, k), (c, e) in helped.items():
    if pid is None or int(p) == pid: ops[k, d] += c; ex[k, d] = e
if ops:
    print("-- instructions left to the interpreter: calls (whole run), d = the fast form gave up on these operands")
    top = ops.most_common(40); src = "\n".join(".long 0x" + ex[x] for x, _ in top)
    subprocess.run(["clang", "-arch", "arm64", "-c", "-x", "assembler", "-", "-o", "/tmp/.hao-ops.o"], input=src, text=True)
    dis = [l.split("\t", 1)[1] for l in subprocess.run(["otool", "-tV", "/tmp/.hao-ops.o"], capture_output=True, text=True).stdout.splitlines() if l[:1] == "0"]; os.remove("/tmp/.hao-ops.o")
    for (x, v), d in zip(top, dis): print("%12d %s %s  %s" % (v, "d" if x[1] == "1" else " ", ex[x], d.replace("\t", " ")))
def disassemble(arch, data, out):
    subprocess.run(["clang", "-arch", arch, "-c", "-x", "assembler", "-", "-o", "/tmp/.hao-b.o"], input=".byte " + ",".join(str(x) for x in data), text=True)
    for l in subprocess.run(["otool", "-tV", "/tmp/.hao-b.o"], capture_output=True, text=True).stdout.splitlines():
        if "\t" in l and l[:1] == "0": out.append((int(l.split("\t")[0], 16), l.split("\t", 1)[1].replace("\t", " ")))
    os.remove("/tmp/.hao-b.o")
if "at" in opt and marks:      # which kinds of Intel instructions the samples of all blocks stopped at
    data = b"".join(bytes.fromhex(m[48:]).ljust(16, b"\x90") + b"\x90" * 16 for m in marks if len(m) == 80); got = []; first = {}
    disassemble("x86_64", data, got)
    for o, x in got:
        if o % 32 == 0: first[o] = x
    import re
    c = collections.Counter(re.sub(r"0x[0-9a-f]+(?=\(%rbx)", "S", re.sub(r"\$0x[0-9a-f]+|\$-0x[0-9a-f]+", "$N", x)).split("  ##")[0] for x in first.values()); k = sum(c.values()) or 1
    print("-- instructions the samples stopped at"); [print("%6.1f%% %s" % (100 * v / k, x)) for x, v in c.most_common(int(opt["at"]))]
for b, v in block.most_common(int(opt.get("code", 0))):
    c = next((c for (p, n_), c in code.items() if n_ == b and (pid is None or int(p) == pid)), None)
    if not c: continue
    print("== %s: %d samples" % (b, v)); g = []; h = []
    disassemble("arm64", b"".join(bytes.fromhex(c[0][i:i + 8])[::-1] for i in range(0, len(c[0]), 8)), g)
    for _, x in g: print("      " + x)
    print("   --"); disassemble("x86_64", bytes.fromhex(c[1]), h); end = max(spots[b]) + 24
    for i, (o, x) in enumerate(h):
        if o > end: break
        nxt = h[i + 1][0] if i + 1 < len(h) else o + 16
        s = sum(k for q, k in spots[b].items() if o <= q < nxt)
        print("%5s %4x  %s" % (s or "", o, x))
