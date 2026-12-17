"""Functions that run only while something is on screen.

Usage: python tools/calls_diff.py without.txt with.txt [with2.txt ...]
(F4 recordings, calls_<n>.txt.) Prints the call targets present in every "with" recording and absent from the
"without" one, with their call counts.
"""
import sys


def load(path):
    out = {}
    for line in open(path):
        pc, n = line.split()
        out[int(pc, 16)] = int(n)
    return out


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    base = load(sys.argv[1])
    withs = [load(p) for p in sys.argv[2:]]
    only = sorted(set.intersection(*(set(w) for w in withs)) - set(base))
    print("%d functions only with it on screen (of %d / %d)" % (len(only), len(base), len(withs[0])))
    for pc in only:
        print("0x%06x  %s" % (pc, " ".join(str(w[pc]) for w in withs)))


if __name__ == "__main__":
    main()
