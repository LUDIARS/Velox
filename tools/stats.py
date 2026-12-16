"""Summarize the 20 warm reopens; reject missing, duplicate or mixed samples."""
import statistics
import sys

samples = {"open": {}, "index": {}}
for line in sys.stdin:
    kind, *rest = line.split() or [""]
    if kind not in samples:
        continue
    row = dict(field.split("=", 1) for field in rest)
    n = int(row["run"])
    if n:
        if n in samples[kind]:
            sys.exit("duplicate run")
        samples[kind][n] = row

for rows in samples.values():
    if set(rows) != set(range(1, 21)):
        sys.exit("incomplete benchmark")
for kind, key in [("open", "bytes"), ("index", "lines")]:
    values = {r[key] for r in samples[kind].values()}
    if len(values) != 1:
        sys.exit("inconsistent samples")
    print(key, values.pop())
print("ms median max")
for metric in "total dispatch prepare mmap encoding_ms split glyph submit present index_ms".split():
    kind = "index" if metric == "index_ms" else "open"
    values = [float(row[metric]) for row in samples[kind].values()]
    print(metric, f"{statistics.median(values):.6f}", f"{max(values):.6f}")
