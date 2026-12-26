"""seal.py TOOLS_FOLDER APP [--name-only]: makes the file list a converted app is sealed with match the converted programs.

An app's signature covers _CodeSignature/CodeResources, the list of its files with their hashes; for a program in the
app it names the program's signature. The conversion gives every program a new Intel part with a new signature, so the
maker's list no longer fits. macOS checks it when a helper program asks for something that needs a permission: with a
wrong list it does not count the helper to the app, and the permission the user gave the app has no effect.
So the entries of the converted programs are set again, and the signature of the Intel part (ad hoc) is bound to the new
list. HaoRuntime is left out of the list: it is not the maker's, and a newer translator must not change the app's
identity, or macOS would ask for every permission again. No check is turned off, and the ARM part keeps its signature.
The app's main program also gets a table that lists its Intel part only (hide_arm, the first step; --name-only stops
there). macOS names an app by all the parts its main program lists, and gives up when they were signed by different
people: it then refuses the Desktop, the microphone and everything else that needs a permission without asking. The ARM
part stays in the file, unchanged, where the translator finds it (runtime/include/hao/fat.h); which ARM part belongs to
the Intel part is still covered by the Intel part's signature. This step leaves the app's identity as it is.
Inner apps first, as the outer list names them. A framework keeps the maker's list: its own signature is an ARM one,
which cannot be made again. Running it again changes nothing."""
import hashlib
import os
import plistlib
import struct
import sys

sys.path.insert(0, sys.argv[1])
import hao_codesig  # noqa: E402

here = os.path.dirname(os.path.abspath(__file__))
text = open(os.path.join(here, "launch-info.py")).read().split("\ntop = ")[0]
common = {"__name__": "launch_info"}
exec(compile(text, "launch-info.py", "exec"), common)   # x86_slice, replace
x86_slice, replace = common["x86_slice"], common["replace"]
SLOT = hao_codesig.CSSLOT_RESOURCEDIR
INTEL, ARM = struct.pack(">I", 0x01000007), struct.pack(">I", 0x0100000C)
RUNTIME_RULE = "^MacOS/HaoRuntime/"


def stub_of(path):
    """(file bytes, slice offset, slice size) of a converted program, else None"""
    if os.path.islink(path) or not os.path.isfile(path) or not os.access(path, os.X_OK):
        return None
    with open(path, "rb") as f:
        head = f.read(1024)
        at = x86_slice(head)
        if not at:
            return None
        f.seek(at[0])
        if b"__hao_slice" not in f.read(32768):
            return None
        f.seek(0)
        return (f.read(),) + at


def hide_arm(app):
    """lists the Intel part only: its entry, an empty one, then the ARM part's behind the end of the table"""
    contents = os.path.join(app, "Contents")
    with open(os.path.join(contents, "Info.plist"), "rb") as f:
        exe = os.path.join(contents, "MacOS", plistlib.load(f)["CFBundleExecutable"])
    main = stub_of(exe)
    if not main:
        return False
    data = main[0]
    magic, n = struct.unpack_from(">II", data)
    entries = sorted((data[8 + 20 * k:28 + 20 * k] for k in range(n)), key=lambda e: e[:4] != INTEL)
    if magic != 0xCAFEBABE or n != 2 or entries[0][:4] != INTEL or entries[1][:4] != ARM:
        return False   # done before, or more than one ARM part
    table = struct.pack(">II", magic, 1) + entries[0] + bytes(20) + entries[1]
    if any(data[48:len(table)]):
        return False
    replace(exe, table + data[len(table):])
    return True


def cdhash(stub):
    """as macOS names a signature: its strongest CodeDirectory, SHA-256 cut to 20 bytes"""
    cd, hash_type = max(((c[0], c[1]) for c in hao_codesig.code_directories(stub)), key=lambda c: hao_codesig.HASH_RANK[c[1]])
    return hao_codesig.digest(hash_type, bytes(stub[cd:cd + int.from_bytes(stub[cd + 4:cd + 8], "big")]))[:20]


def one(app):
    contents = os.path.join(app, "Contents")
    seal = os.path.join(contents, "_CodeSignature", "CodeResources")
    with open(os.path.join(contents, "Info.plist"), "rb") as f:
        exe = os.path.join(contents, "MacOS", plistlib.load(f)["CFBundleExecutable"])
    main = stub_of(exe)
    if not main or not os.path.isfile(seal):
        return False
    data, off, size = main
    stub = data[off:off + size]
    with open(seal, "rb") as f:
        old = f.read()
    bound = hao_codesig.special_slots(stub, SLOT)
    if not bound:
        return False
    if any(hao_codesig.digest(t, old) != h for t, h in bound.items()):
        raise ValueError("its file list is not the one it was signed with")
    plist = plistlib.loads(old)
    for name, entry in plist.get("files2", {}).items():
        path = os.path.join(contents, name)
        inner = path
        if isinstance(entry, dict) and "cdhash" in entry and os.path.isdir(path):
            if not name.endswith(".app"):
                continue
            with open(os.path.join(path, "Contents", "Info.plist"), "rb") as f:
                inner = os.path.join(path, "Contents", "MacOS", plistlib.load(f)["CFBundleExecutable"])
        got = stub_of(inner)
        if not got:
            continue
        if isinstance(entry, dict) and "cdhash" in entry:
            h = cdhash(got[0][got[1]:got[1] + got[2]])
            entry["cdhash"], entry["requirement"] = h, 'cdhash H"%s"' % h.hex()
        elif isinstance(entry, dict) and "hash2" in entry:
            entry["hash2"] = hashlib.sha256(got[0]).digest()
            if "hash" in entry:
                entry["hash"] = hashlib.sha1(got[0]).digest()
            if name in plist.get("files", {}):
                v = plist["files"][name]
                if isinstance(v, dict):
                    v["hash"] = hashlib.sha1(got[0]).digest()
                else:
                    plist["files"][name] = hashlib.sha1(got[0]).digest()
    if os.path.isdir(os.path.join(contents, "MacOS", "HaoRuntime")):
        plist.setdefault("rules2", {})[RUNTIME_RULE] = {"omit": True, "weight": 3000.0}
    new = plistlib.dumps(plist)
    if plistlib.loads(new) == plistlib.loads(old):
        return False
    stub = hao_codesig.bind_special_slots(stub, {SLOT: new})
    replace(exe, data[:off] + stub + data[off + size:])
    replace(seal, new)
    return True


top = sys.argv[2]
apps = [top] + [os.path.join(d, n) for d, dirs, _ in os.walk(top) for n in dirs
                if n.endswith(".app") and not os.path.islink(os.path.join(d, n))]
changed = named = 0
for a in sorted(apps, key=lambda p: -p.count("/")):
    try:
        named += hide_arm(a)
        changed += "--name-only" not in sys.argv and one(a)
    except (OSError, KeyError, ValueError, AttributeError, plistlib.InvalidFileException) as e:
        print("  file list not renewed in %s: %s" % (os.path.relpath(a, os.path.dirname(top)), e))
        if a == top:
            sys.exit(1)
print("Main programs that macOS can name now: %d, file lists renewed: %d" % (named, changed))
