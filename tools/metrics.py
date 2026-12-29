"""App-independent aggregation of normalized warm timing samples in ms."""
import math
import statistics


def summarize(samples, thresholds):
    if not samples or not samples[0]:
        raise ValueError("no warm samples")
    fields = samples[0].keys()
    if not thresholds.keys() <= fields or any(row.keys() != fields for row in samples):
        raise ValueError("inconsistent metrics")
    result = {}
    for name in fields:
        values = [row[name] for row in samples]
        if any(type(v) not in (int, float) or not math.isfinite(v) or v < 0 for v in values):
            raise ValueError(f"invalid time: {name}")
        entry = {"median": statistics.median(values), "max": max(values)}
        if name in thresholds:
            limit = thresholds[name]
            if not math.isfinite(limit) or limit <= 0:
                raise ValueError("threshold must be positive and finite")
            entry.update(threshold=limit, over=sum(v > limit for v in values))
        result[name] = entry
    return result


def compare(reference, current):
    """Changing the tested revision is allowed. All conditions must match."""
    before, after = reference["conditions"], current["conditions"]
    if not before or before != after or "未確認" in before.values():
        raise ValueError("different or unverified measurement conditions")
    summaries = []
    for report in (reference, current):
        samples = report["samples"]
        if len(samples) != before["runs"]:
            raise ValueError("invalid sample count")
        summaries.append(summarize(samples, report["thresholds"]))
    a, b = summaries
    if reference["thresholds"] != current["thresholds"] or a.keys() != b.keys():
        raise ValueError("different thresholds or metrics")
    return {k: b[k]["median"] - a[k]["median"] for k in a}
