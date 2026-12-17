"""Summarize F7 [draw] captures in boot.log by GIF path, VU1 program, frame buffer and primitive type."""
import re
import sys
from collections import defaultdict

cap = None
caps = []
for line in open(sys.argv[1] if len(sys.argv) > 1 else "boot.log", errors="replace"):
    m = re.match(r"\[draw\] ---- vsync (\d+)", line)
    if m:
        cap = {"vsync": m.group(1), "rows": []}
        caps.append(cap)
        continue
    if cap is not None and line.startswith("[draw] path="):
        f = dict(re.findall(r"(\w+)=(\([^)]*\)-\([^)]*\)|\S+)", line[7:]))
        cap["rows"].append(f)
for c in caps:
    agg = defaultdict(lambda: [0, 0, 1 << 30, 1 << 30, -(1 << 30), -(1 << 30)])
    for f in c["rows"]:
        k = (f["path"], f.get("vu", "-"), f["fbp"], f["prim"], f["tme"])
        a = agg[k]
        a[0] += 1
        a[1] += int(f["n"])
        x0, y0, x1, y1 = map(int, re.findall(r"-?\d+", f["rect"]))
        a[2] = min(a[2], x0); a[3] = min(a[3], y0); a[4] = max(a[4], x1); a[5] = max(a[5], y1)
    print("== vsync %s" % c["vsync"])
    for k, a in sorted(agg.items()):
        print("  path=%s vu=%-4s fbp=%-4s prim=%s tme=%s states=%4d prims=%6d rect=(%d,%d)-(%d,%d)" % (k + tuple(a)))
