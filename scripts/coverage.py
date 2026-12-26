#!/usr/bin/env python3
"""coverage.py [-n N | --try] FILE_OR_APP...: the ARM instructions that the translator has no fast form for, before anything is run.
Every instruction of the programs is asked about; those in the innermost loops count most (a loop: from a backward conditional
branch's target to the branch, at most 200 instructions). With --try, instead: is there a block the encoder rejects (it would be
left to the interpreter)? None may be. Needs scripts/build-profile.sh and nothing of the app is started."""
import collections, ctypes, os, re, struct, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__)); a = sys.argv[1:]; top = 40
attempt = a[:1] == ["--try"]
if attempt: a = a[1:]
if a[:1] == ["-n"]: top = int(a[1]); a = a[2:]
lib = ctypes.CDLL(os.path.join(here, "../build/profile/libhao.dylib"))
def slices(path):
    d = open(path, "rb").read()
    if d[:4] == b"\xca\xfe\xba\xbe":
        for k in range(struct.unpack(">I", d[4:8])[0]):
            c, _, o, n, _ = struct.unpack(">5I", d[8 + 20 * k:28 + 20 * k])
            if c == 0x100000C: return d[o:o + n]
    return d if d[:8] == b"\xcf\xfa\xed\xfe\x0c\0\0\x01" else b""
def code(d):
    p = 32
    for _ in range(struct.unpack("<I", d[16:20])[0]):
        c, l = struct.unpack("<2I", d[p:p + 8])
        if c == 0x19:
            for k in range(struct.unpack("<I", d[p + 64:p + 68])[0]):
                q = p + 72 + 80 * k; ad, sz, off = struct.unpack("<QQI", d[q + 32:q + 52]); fl = struct.unpack("<I", d[q + 64:q + 68])[0]
                if fl & 0x80000000 and b"stub" not in d[q:q + 16]: yield d[off:off + (sz & ~3)]
        p += l
files = []
for x in a:
    if os.path.isdir(x):
        for r, _, f in os.walk(x): files += [os.path.join(r, n) for n in f if not os.path.islink(os.path.join(r, n)) and os.path.getsize(os.path.join(r, n)) > 4096]
    else: files.append(x)
rows = collections.Counter(); loops = collections.Counter(); where = collections.defaultdict(collections.Counter); total = 0; CAP = 1 << 20
out = (ctypes.c_uint32 * (3 * CAP))()
for path in files:
    with open(path, "rb") as f:
        if f.read(4) not in (b"\xca\xfe\xba\xbe", b"\xcf\xfa\xed\xfe"): continue
    d = slices(path)
    for t in code(d) if d else ():
        if attempt:
            n = ctypes.c_uint32(); m = lib.hao_profile_try(t, len(t) // 4, out, 8, ctypes.byref(n)); total += n.value; rows[0] += m
            for k in range(min(m, 8)):
                at, l = out[2 * k:2 * k + 2]; print("%s: %s" % (os.path.basename(path), t[4 * at:4 * (at + l)].hex()))
            continue
        total += len(t) // 4
        for k in range(lib.hao_profile_cover(t, len(t) // 4, out, CAP)):
            i, c, n = out[3 * k:3 * k + 3]; rows[i] += c; loops[i] += n; where[i][os.path.basename(path)] += n
if attempt: sys.exit("%d blocks, %d rejected" % (total, rows[0]) if rows[0] else print("%d blocks, none rejected" % total))
# names: registers and constants taken out, so that the forms of one instruction stand together
ins = list(rows); src = "".join(".long 0x%08x\n" % i for i in ins); forms = collections.Counter(); inner = collections.Counter(); eg = {}; wh = collections.defaultdict(collections.Counter)
with tempfile.TemporaryDirectory() as td:
    open(td + "/a.s", "w").write(src); subprocess.run(["clang", "-arch", "arm64", "-c", td + "/a.s", "-o", td + "/a.o"], check=True)
    dis = subprocess.run(["objdump", "-d", "--no-show-raw-insn", "--mattr=+all", td + "/a.o"], capture_output=True, text=True).stdout
for i, l in zip(ins, [x for x in dis.splitlines() if re.match(r"\s*[0-9a-f]+:", x)]):
    s = l.split(":", 1)[1].split("//")[0].split(";")[0].split("<")[0].strip().replace("\t", " "); f = re.sub(r"\b([vxwqdshb])\d+", r"\1", re.sub(r"#-?(0x)?[0-9a-f.]+", "#n", s)); f = re.sub(r"\[\d+\]", "[k]", f); f = re.sub(r"\b[xw]zr\b", lambda m: m[0][0], f)
    forms[f] += rows[i]; inner[f] += loops[i]; eg.setdefault(f, "%08x %s" % (i, s)); wh[f].update(where[i])
print("%d instructions, %d (%.3f%%) without a fast form, %d of them in loops" % (total, sum(rows.values()), 100 * sum(rows.values()) / max(1, total), sum(loops.values())))
print("  loops    all  form")
for f, n in sorted(forms.items(), key=lambda z: (-inner[z[0]], -z[1]))[:top]: print("%7d %6d  %-44s %-44s %s" % (inner[f], n, f, eg[f], " ".join("%s:%d" % z for z in wh[f].most_common(2))))
