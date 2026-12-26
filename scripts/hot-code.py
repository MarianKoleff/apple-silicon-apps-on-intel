#!/usr/bin/env python3
"""Which code of a converted app is hot.  hot-code.py MAP SAMPLE...
MAP: PREFIX.PID, written by an app started with HAO_JIT_MAP=PREFIX. SAMPLE: `sample PID 5 -mayDie -file SAMPLE`
of the same process. Prints the busiest 256-byte pieces of the app's own code per thread kind (needs an own count of 1 ms samples)."""
import bisect, collections, re, sys
code, info = [], []
for l in open(sys.argv[1], errors="replace"):
    if l[0] == "#": print(l.strip()); continue
    p = l.rstrip("\n").split(" ", 3)
    if len(p) == 4: info.append((int(p[0], 16), int(p[2], 16), p[3].rsplit("/", 1)[-1]))
info.sort(); code = [i[0] for i in info]
line = re.compile(r"^([ +!:|]*)(\d+) (.*)$")
for f in sys.argv[2:]:
    stack, own, lib, thread, total = [], collections.Counter(), collections.Counter(), "", collections.Counter()
    def close(depth):
        while stack and stack[-1][0] >= depth:
            d, n, kids, at, th = stack.pop()
            if at is not None and n - kids > 0:
                k = bisect.bisect_right(code, at) - 1
                name = (info[k][2], info[k][1] & ~255) if k >= 0 and at - code[k] < 1 << 18 else ("?", 0)
                own[(th, name)] += n - kids; lib[(th, name[0])] += n - kids; total[th] += n - kids
    for l in open(f, errors="replace"):
        if l.startswith("Total number"): break
        m = line.match(l.rstrip("\n"))
        if not m: continue
        depth, n, what = len(m[1]), int(m[2]), m[3].strip()
        close(depth)
        if what.startswith("Thread_"): thread = re.sub(r"^Thread_\d+:? *", "", what)[:34] or "main?"
        a = re.search(r"\?\?\?.*\[(0x[0-9a-f]+)", what)
        if stack: stack[-1][2] += n
        stack.append([depth, n, 0, int(a[1], 16) if a else None, thread])
    close(-1)
    print("==", f)
    for th, n in total.most_common(3):
        print("  thread", th, "own code", n, [(k[1], v) for k, v in lib.most_common() if k[0] == th][:5])
        for (t, name), v in [x for x in own.most_common() if x[0][0] == th][:14]: print("    %5d  %s+%#x" % (v, *name))
