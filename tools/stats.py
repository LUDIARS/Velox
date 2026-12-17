"""Validate warm-up and all 20 ordered pairs before reporting warm samples."""
import math
import statistics
import sys

samples = {"open": [], "index": []}
complete = False
for line in sys.stdin:
    if line.strip() == "benchmark complete":
        if complete or len(samples["index"]) != 21:
            sys.exit("unexpected completion marker")
        complete = True
        continue
    kind, *rest = line.split() or [""]
    if kind not in samples:
        continue
    row = dict(field.split("=", 1) for field in rest)
    expected = "open" if len(samples["open"]) == len(samples["index"]) else "index"
    if complete or kind != expected or int(row["run"]) != len(samples[kind]):
        sys.exit("unexpected sample order")
    if kind == "open":
        if (row.get("queued") != "1" or row.get("optimal") != "1"
                or not 0 <= int(row["image"]) < int(row["images"])
                or any(int(row[k]) <= 0 for k in ("bytes", "text", "width", "height"))):
            sys.exit("invalid presentation")
    samples[kind].append(row)

if not complete or any(len(rows) != 21 for rows in samples.values()):
    sys.exit("incomplete benchmark")
for kind, key in [("open", "bytes"), ("index", "lines"), ("open", "text"),
                  ("open", "width"), ("open", "height")]:
    values = {r[key] for r in samples[kind]}
    if len(values) != 1:
        sys.exit("inconsistent samples")
    print(key, values.pop())
print("ms median max")
for metric in "total dispatch prepare mmap encoding_ms split glyph acquire submit present index_ms".split():
    kind = "index" if metric == "index_ms" else "open"
    values = [float(row[metric]) for row in samples[kind][1:]]
    if not all(math.isfinite(v) and v >= 0 for v in values):
        sys.exit("invalid timing")
    print(metric, f"{statistics.median(values):.6f}", f"{max(values):.6f}")
