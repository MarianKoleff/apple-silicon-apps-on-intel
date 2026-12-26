"""launch-info.py TOOLS_FOLDER APP: lets macOS start a converted app without a restart of its process.

The translator needs OBJC_DISABLE_TAG_OBFUSCATION=YES before the process begins, and restarts the program (execve) when
it is missing. macOS counts an exec as a new version of the process: Control Center, which got the first one from
LaunchServices, then refuses the app ("process has mismatched pid version"), and its menu bar icon never appears.
So the switch goes into LSEnvironment of the Info.plist, which LaunchServices sets itself. The Intel stub's signature
covers the Info.plist, so its hash there is set again (the stub is signed ad hoc; the ARM program keeps its own).
Done for the app and every .app inside it whose main program is converted. Running it again changes nothing."""
import os
import plistlib
import struct
import sys

sys.path.insert(0, sys.argv[1])
import hao_codesig  # noqa: E402

KEY = "OBJC_DISABLE_TAG_OBFUSCATION"
SLOT = hao_codesig.CSSLOT_INFOSLOT


def x86_slice(data):
    """(offset, size) of the x86_64 slice of a universal file, or None"""
    if len(data) < 8:
        return None
    magic, n = struct.unpack_from(">II", data)
    if magic not in (0xCAFEBABE, 0xCAFEBABF) or n > 16:
        return None
    size = 32 if magic == 0xCAFEBABF else 20
    for k in range(n):
        f = struct.unpack_from(">IIQQ" if size == 32 else ">IIII", data, 8 + k * size)
        if f[0] == 0x01000007:
            return f[2], f[3]
    return None


def replace(path, data):
    tmp = path + ".new"
    with open(tmp, "wb") as f:
        f.write(data)
    os.chmod(tmp, os.stat(path).st_mode & 0o7777)
    os.rename(tmp, path)


def one(app):
    info = os.path.join(app, "Contents", "Info.plist")
    with open(info, "rb") as f:
        old = f.read()
    plist = plistlib.loads(old)
    env = plist.get("LSEnvironment")
    if not isinstance(env, dict):
        env = {}
    if env.get(KEY) == "YES":
        return False
    exe = os.path.join(app, "Contents", "MacOS", plist["CFBundleExecutable"])
    with open(exe, "rb") as f:
        data = f.read()
    at = x86_slice(data)
    if not at or b"__hao_slice" not in data[at[0]:at[0] + 32768]:
        return False   # not one of ours
    stub = data[at[0]:at[0] + at[1]]
    plist["LSEnvironment"] = dict(env, **{KEY: "YES"})
    new = plistlib.dumps(plist, fmt=plistlib.FMT_BINARY if old.startswith(b"bplist") else plistlib.FMT_XML, sort_keys=False)
    bound = hao_codesig.special_slots(stub, SLOT)
    if bound:
        if any(hao_codesig.digest(t, old) != h for t, h in bound.items()):
            raise ValueError("its Info.plist is not the one it was signed with")
        stub = hao_codesig.bind_special_slots(stub, {SLOT: new})
        replace(exe, data[:at[0]] + stub + data[at[0] + at[1]:])
    replace(info, new)
    return True


top = sys.argv[2]
apps = [top] + [os.path.join(d, n) for d, dirs, _ in os.walk(top) for n in dirs
                if n.endswith(".app") and not os.path.islink(os.path.join(d, n))]
changed = 0
for a in apps:
    try:
        changed += one(a)
    except (OSError, KeyError, ValueError, AttributeError, plistlib.InvalidFileException) as e:
        print("  start setting not added to %s: %s" % (os.path.relpath(a, os.path.dirname(top)), e))
        if a == top:
            sys.exit(1)
print("Start setting added: %d" % changed)
