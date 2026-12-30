"""Velox --bench adapter. Accept exactly one warm-up and 20 ordered pairs."""
import math
import re
import sys

from metrics import summarize

RUNS = 20
STAGES = "dispatch prepare mmap encoding_ms split glyph acquire submit present".split()
TIMES = ["total", *STAGES, "index_ms"]
CONDITIONS = "bytes lines encoding estimate text width height images".split()
GPU = "[Pictor] Using GPU: "


def fields(kind, tokens, run):
    row = {}
    for token in tokens:
        key, sep, value = token.partition("=")
        if not sep or key in row:
            raise ValueError("malformed or duplicate field")
        row[key] = value
    expected = ({"run", "lines", "index_ms"} if kind == "index" else
                {"run", "bytes", "encoding", "estimate", "text", "width", "height",
                 "images", "image", "queued", "optimal", "total", *STAGES})
    if row.keys() != expected or row["run"] != str(run):
        raise ValueError(f"invalid {kind} fields or run order")
    for key, value in row.items():
        if key in TIMES:
            if not re.fullmatch(r"[0-9]+(?:\.[0-9]+)?", value):
                raise ValueError(f"invalid {key}")
            row[key] = float(value)
            if not math.isfinite(row[key]):
                raise ValueError("non-finite time")
        elif key != "encoding":
            if not re.fullmatch(r"[0-9]+", value):
                raise ValueError(f"invalid {key}")
            row[key] = int(value)
            if row[key] == 0 and key not in ("image", "run"):
                raise ValueError(f"zero {key}")
    if kind == "open":
        if (row["queued"] != 1 or row["optimal"] != 1 or row["image"] >= row["images"]
                or row["encoding"] not in ("UTF8", "SJIS")):
            raise ValueError("invalid presentation")
        # Logged values are rounded independently to six decimal places.
        if row["total"] + 0.00001 < sum(row[k] for k in STAGES):
            raise ValueError("stages exceed total")
    return row


def parse(lines):
    pairs = []
    opened = conditions = gpu = None
    complete = False
    for line in lines:
        line = line.strip()
        if not line:
            continue
        if line.startswith(GPU):
            if gpu is not None or opened or pairs:
                raise ValueError("unexpected GPU record")
            gpu = line[len(GPU):].strip()
            continue
        if line.startswith(("[Pictor", "libunwind:", "count ")):
            continue
        if complete:
            raise ValueError("trailing benchmark data")
        if line == "benchmark complete":
            if opened or len(pairs) != RUNS + 1:
                raise ValueError("incomplete benchmark")
            complete = True
            continue
        kind, *tokens = line.split()
        if len(pairs) > RUNS or kind != ("index" if opened else "open"):
            raise ValueError("unexpected record or sample order")
        record = fields(kind, tokens, len(pairs))
        if kind == "open":
            opened = record
            continue
        record.update(opened)
        opened = None
        current = {k: record[k] for k in CONDITIONS}
        if conditions is not None and conditions != current:
            raise ValueError("inconsistent sample conditions")
        conditions = current
        pairs.append({k: record[k] for k in TIMES})
    if not complete:
        raise ValueError("missing completion marker")
    return conditions, gpu, pairs[1:]


def main():
    conditions, _, samples = parse(sys.stdin)
    for key in ("bytes", "lines", "text", "width", "height"):
        print(key, conditions[key])
    print("ms median max")
    for metric, entry in summarize(samples, {}).items():
        print(metric, f"{entry['median']:.6f}", f"{entry['max']:.6f}")


if __name__ == "__main__":
    try:
        main()
    except ValueError as exc:
        sys.exit(str(exc))
