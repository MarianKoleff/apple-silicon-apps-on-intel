#!/usr/bin/python3
"""Lists the public C functions of macOS that pass or return a structure, vector or complex number in a different way on Apple
silicon and on Intel, as entries for runtime/src/sigdb_public.inc. The upstream table (sigdb_gen.inc) has only those that
macOS's own programs import; other makers' apps may call any of them (mstats, for one).

Usage: scripts/signatures.py [SDK] > runtime/src/sigdb_public.inc     (Command Line Tools only; about a minute)
Reads the headers with Apple's libclang. An entry already in the upstream tables is checked against ours and left out."""
import concurrent.futures as cf, ctypes as C, glob, os, re, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
clt = '/Library/Developer/CommandLineTools'

class Str(C.Structure): _fields_ = [('d', C.c_void_p), ('f', C.c_uint)]
class Cur(C.Structure): _fields_ = [('k', C.c_int), ('x', C.c_int), ('d', C.c_void_p * 3)]
class Typ(C.Structure): _fields_ = [('k', C.c_int), ('d', C.c_void_p * 2)]
VIS = C.CFUNCTYPE(C.c_int, Cur, Cur, C.c_void_p)
FVIS = C.CFUNCTYPE(C.c_int, Cur, C.c_void_p)
L = C.CDLL(clt + '/usr/lib/libclang.dylib')
def fn(name, res, *args):
    f = getattr(L, 'clang_' + name); f.restype = res; f.argtypes = args; return f
createIndex = fn('createIndex', C.c_void_p, C.c_int, C.c_int)
parse = fn('parseTranslationUnit', C.c_void_p, C.c_void_p, C.c_char_p, C.POINTER(C.c_char_p), C.c_int, C.c_void_p, C.c_uint, C.c_uint)
tuCursor = fn('getTranslationUnitCursor', Cur, C.c_void_p)
visit = fn('visitChildren', C.c_uint, Cur, VIS, C.c_void_p)
fields = fn('Type_visitFields', C.c_uint, Typ, FVIS, C.c_void_p)
spelling = fn('getCursorSpelling', Str, Cur); mangled = fn('Cursor_getMangling', Str, Cur)
cstr = fn('getCString', C.c_char_p, Str)
ctype = fn('getCursorType', Typ, Cur); canon = fn('getCanonicalType', Typ, Typ); result = fn('getResultType', Typ, Typ)
nargs = fn('getNumArgTypes', C.c_int, Typ); arg = fn('getArgType', Typ, Typ, C.c_uint); variadic = fn('isFunctionTypeVariadic', C.c_uint, Typ)
pointee = fn('getPointeeType', Typ, Typ); sizeof = fn('Type_getSizeOf', C.c_longlong, Typ); alignof = fn('Type_getAlignOf', C.c_longlong, Typ)
elem = fn('getElementType', Typ, Typ); count = fn('getNumElements', C.c_longlong, Typ); decl = fn('getTypeDeclaration', Cur, Typ)
offset = fn('Cursor_getOffsetOfField', C.c_longlong, Cur); bits = fn('getFieldDeclBitWidth', C.c_int, Cur)
isdef = fn('isCursorDefinition', C.c_uint, Cur); storage = fn('Cursor_getStorageClass', C.c_int, Cur); enumint = fn('getEnumDeclIntegerType', Typ, Cur)
tspell = fn('getTypeSpelling', Str, Typ)

SCALAR = {3: 'B', 4: 'C', 5: 'C', 8: 'S', 9: 'I', 10: 'Q', 11: 'Q', 13: 'c', 14: 'c', 16: 's', 17: 'i', 18: 'q', 19: 'q', 21: 'f', 22: 'd', 32: 'h',
          27: '@', 28: '#', 29: ':', 109: '@', 2: 'v'}
class No(Exception): pass

def members(t):
    out = []
    def one(c, _): out.append((c.k, c.x, tuple(c.d))); return 1
    cb = FVIS(one); fields(t, cb, None)
    return [Cur(k, x, (C.c_void_p * 3)(*d)) for k, x, d in out]

def look(t):
    """encoding, leaves [(offset, size, 'f'/'i', kind)] of a value of this type; raises No for what the runtime cannot spell"""
    t = canon(t); k = t.k
    if k == 23: raise No('long double')
    if k in (12, 20): raise No('__int128')
    if k in SCALAR:
        s = SCALAR[k]
        return s, [] if s == 'v' else [(0, sizeof(t), 'f' if s in 'fdh' else 'i', s)]
    if k == 101:                                                    # a pointer
        p = canon(pointee(t))
        if p.k in (110, 111): return '^?', [(0, 8, 'i', '^')]
        return ('*' if p.k in (13, 14) else '^v'), [(0, 8, 'i', '^')]
    if k == 102: return '@?', [(0, 8, 'i', '^')]                     # a block
    if k == 103: return '^v', [(0, 8, 'i', '^')]
    if k == 106: return look(enumint(decl(t)))
    if k == 100:
        e, l = look(elem(t)); return 'j' + e, l + [(sizeof(elem(t)), l[0][1], l[0][2], l[0][3])]
    if k in (113, 176):                                              # a vector
        e, l = look(elem(t)); n = count(t)                            # three elements take the room of four
        return '!%d%s' % (4 if n == 3 else n, e), [(0, sizeof(t), 'v', '!')]
    if k == 112:
        e, l = look(elem(t)); n, z = count(t), sizeof(elem(t))
        if n > 4096: raise No('large array')
        return '[%d%s]' % (n, e), [(i * z + o, s, c, q) for i in range(min(n, 64)) for o, s, c, q in l]
    if k == 105:
        d = decl(t); union = d.k == 3; body, leaves = '', []
        if d.k == 4: raise No('C++ class')
        for f in members(t):
            b = bits(f); o = offset(f)
            if b >= 0:
                body += 'b%d' % b
                if b: leaves += [(o // 8, max(1, (b + 7) // 8), 'i', 'b')]
                continue
            e, l = look(ctype(f)); body += e; leaves += [(o // 8 + x, s, c, q) for x, s, c, q in l]
        name = cstr(spelling(d)).decode()
        if not re.fullmatch(r'\w+', name): name = '?'
        return ('(%s=%s)' if union else '{%s=%s}') % (name, body), leaves
    raise No('type %d %s' % (k, cstr(tspell(t)).decode()))

def differs(t, leaves, res):
    """is a value of this type passed differently by the two?"""
    t = canon(t); n = sizeof(t)
    if t.k not in (100, 105, 113, 176) or n == 0: return False
    kinds = {l[3] for l in leaves}
    if t.k in (113, 176): return n > 16 or n < 8
    if '!' in kinds: return True
    if len(kinds) == 1 and kinds <= set('fdh') and len(leaves) <= 4 and len({l[0] for l in leaves}) == len(leaves):   # an HFA
        return not (len(leaves) == 1 or (len(leaves) == 2 and kinds == {'d'}))
    if n > 16: return True
    return any(l[2] == 'f' for l in leaves)

def functions(job):
    name, src, sdk = job
    path = '/tmp/hao-signatures-%s.m' % re.sub(r'\W', '_', name)
    args = ['-x', 'objective-c', '-target', 'arm64-apple-macos26.0', '-isysroot', sdk, '-fblocks', '-w', '-ferror-limit=0', '-resource-dir',
            sorted(glob.glob(clt + '/usr/lib/clang/*'))[-1]]
    class File(C.Structure): _fields_ = [('n', C.c_char_p), ('c', C.c_char_p), ('l', C.c_ulong)]
    unit = File(path.encode(), src.encode(), len(src)); argv = (C.c_char_p * len(args))(*[a.encode() for a in args])
    tu = parse(createIndex(0, 0), path.encode(), argv, len(args), C.byref(unit), 1, 1)
    found, odd = {}, {}
    def one(c, _p, _d):
        if c.k == 23 or c.k == 0: return 2
        if c.k != 8 or storage(c) == 3: return 1
        t = canon(ctype(c)); sym = cstr(mangled(c)).decode()
        try:
            r = result(t); e, l = look(r); hit = differs(r, l, True)
            for i in range(max(0, nargs(t))):
                a = arg(t, i); ae, al = look(a); e += ae; hit |= differs(a, al, False)
            if hit:
                if variadic(t): odd[sym] = 'variadic'
                elif isdef(c): pass
                else: found[sym] = e
        except No as x: odd[sym] = str(x)
        return 1
    if tu: visit(tuCursor(tu), VIS(one), None)
    return name, bool(tu), found, odd

def main():
    sdk = sys.argv[1] if len(sys.argv) > 1 else os.path.realpath(clt + '/SDKs/MacOSX.sdk')
    jobs = []
    for f in sorted(glob.glob(sdk + '/System/Library/Frameworks/*.framework')):
        n = os.path.basename(f)[:-10]
        if os.path.exists('%s/Headers/%s.h' % (f, n)): jobs.append((n, '#import <%s/%s.h>\n' % (n, n), sdk))
        for h in glob.glob(f + '/Headers/*.h') if n in ('IOKit', 'Kernel') and n != 'Kernel' else []:
            jobs.append((n + '.' + os.path.basename(h), '#include <%s/%s>\n' % (n, os.path.basename(h)), sdk))
    inc = sdk + '/usr/include/'
    for h in sorted(glob.glob(inc + '*.h') + [x for d in ('malloc', 'mach', 'mach-o', 'sys', 'os', 'dispatch', 'xpc', 'bsm', 'libkern', 'simd', 'net', 'netinet', 'objc', 'CommonCrypto', 'libproc', 'pthread', 'servers', 'device') for x in glob.glob(inc + d + '/*.h')]):
        n = h[len(inc):]; jobs.append((n, '#include <sys/types.h>\n#include <stdio.h>\n#include <%s>\n' % n, sdk))
    found, odd, bad = {}, {}, []
    with cf.ProcessPoolExecutor(min(8, os.cpu_count() or 4)) as pool:
        for name, ok, f, o in pool.map(functions, jobs, chunksize=2):
            if not ok: bad.append(name)
            found.update(f); odd.update(o)
    have = {}
    for t in ('sigdb_gen.inc', 'aggspi_gen.inc', 'vecfn_gen.inc'):
        for m in re.finditer(r'\{"(_\w+)",\s*([^\n]*)\}', open(root + '/runtime/src/' + t).read()): have[m[1]] = m[2].replace('AUDIT_TOKEN', '"{?=[8I]}"').replace('" "', '').strip('"').replace('""', '')
    for m in re.finditer(r'\{"(_\w+)", "', open(root + '/runtime/src/interpose.c').read()): have.setdefault(m[1], None)
    def names(s):                                                    # without names, every pointer alike, inner structures flat
        s = re.sub(r'([{(])\w+=', r'\1?=', s or '')
        while re.search(r'\^+(\{[^{}]*\}|[^\^{(\[?])', s) and s != (t := re.sub(r'\^+(\{[^{}]*\}|[^\^{(\[?v])', '^v', s)): s = t
        while s != (t := re.sub(r'\{\?=((?:\{\?=[^{}]*\})+)\}', lambda m: '{?=' + re.sub(r'\{\?=|\}', '', m[1]) + '}', s)): s = t
        return s.replace('*', '^v')
    both = [k for k in found if have.get(k)]; diff = [k for k in both if names(have[k]) != names(found[k])]
    new = {k: v for k, v in found.items() if k not in have}
    print('/* Made by scripts/signatures.py from %s: do not edit.\n * Public C functions that pass or return a structure, vector or complex number differently on the two\n * processors and are not in the upstream tables, which know only those macOS itself imports. */' % os.path.basename(sdk))
    for k in sorted(new): print('    {"%s", "%s"},' % (k, new[k]))
    e = sys.stderr
    print('headers read: %d, failed: %s' % (len(jobs), bad), file=e)
    print('differing functions: %d, upstream has %d of them, %d with another signature, new: %d' % (len(found), len(both), len(diff), len(new)), file=e)
    for k in diff[:25]: print('  ', k, '\n      upstream', have[k], '\n      ours    ', found[k], file=e)
    ld = [k for k, v in odd.items() if v != 'long double']; print('not spelled: long double %s; others: %s' % (sorted(k for k in odd if k not in ld), [(k, odd[k]) for k in ld]), file=e)

if __name__ == '__main__': main()
