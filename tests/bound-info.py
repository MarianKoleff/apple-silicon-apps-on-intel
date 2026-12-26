"""bound-info.py TOOLS_FOLDER PROGRAM INFO_PLIST: does the Intel stub's signature cover this Info.plist?"""
import struct
import sys
sys.path.insert(0, sys.argv[1])
import hao_codesig as c  # noqa: E402
d, info = open(sys.argv[2], "rb").read(), open(sys.argv[3], "rb").read()
arches = [struct.unpack_from(">IIIII", d, 8 + 20 * k) for k in range(struct.unpack_from(">I", d, 4)[0])]
stub = next(d[f[2]:f[2] + f[3]] for f in arches if f[0] == 0x01000007)
bound = c.special_slots(stub, c.CSSLOT_INFOSLOT)
print("same" if bound and all(c.digest(t, info) == h for t, h in bound.items()) else "different")
