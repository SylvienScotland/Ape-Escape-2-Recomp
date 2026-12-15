"""Find guest RAM that follows a two-state game setting.

Usage: python tools/ramsnap_diff.py off.bin on.bin off.bin on.bin ...
(F8 snapshots, ramsnap_<n>.bin, taken with the setting alternating off/on.)
Prints the 32-bit words whose value is the same in every "off" snapshot, the same in every "on" snapshot,
and different between the two.
"""
import struct
import sys


def words(path):
    data = open(path, "rb").read()
    return struct.unpack("<%dI" % (len(data) // 4), data)


def main():
    paths = sys.argv[1:]
    if len(paths) < 2:
        sys.exit(__doc__)
    snaps = [words(p) for p in paths]
    off, on = snaps[0::2], snaps[1::2]
    hits = []
    for i in range(len(snaps[0])):
        a, b = off[0][i], on[0][i]
        if a == b:
            continue
        if all(s[i] == a for s in off) and all(s[i] == b for s in on):
            hits.append((i * 4, a, b))
    print("%d words follow the setting" % len(hits))
    for addr, a, b in hits[:200]:
        print("0x%08x  off=0x%08x  on=0x%08x" % (addr, a, b))


if __name__ == "__main__":
    main()
