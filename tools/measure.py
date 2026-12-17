"""Local warm-open measurements. Python 3.9.6+ standard library only."""
import argparse
import csv
import hashlib
import html
import json
import math
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile

import fixtures
import metrics
import stats

UNKNOWN = "未確認"


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def verify(path, case):
    size, _, _, expected = fixtures.CASES[case]
    if not path.is_file() or path.stat().st_size != size or sha256(path) != expected:
        raise ValueError(f"{case}: fixture size or SHA-256 mismatch")


def host():
    cpu = platform.processor()
    if sys.platform.startswith("linux"):
        try:
            for line in Path("/proc/cpuinfo").read_text().splitlines():
                if line.startswith("model name"):
                    cpu = line.partition(":")[2].strip()
                    break
        except OSError:
            pass
    return {"os": f"{platform.system()} {platform.release()} {platform.machine()}",
            "cpu": cpu or UNKNOWN, "logical": os.cpu_count() or UNKNOWN}


def launch(exe, path, timeout, raw):
    if not math.isfinite(timeout) or timeout <= 0:
        raise ValueError("invalid timeout")
    exe = exe.resolve(strict=True)
    if not exe.is_file() or (os.name == "nt" and exe.suffix.lower() != ".exe"):
        raise ValueError("expected a viewer executable")
    args = [str(exe), str(path.resolve(strict=True)), "--bench"]
    proc = subprocess.run(args, shell=False, stdin=subprocess.DEVNULL,
                          capture_output=True, timeout=timeout)
    if raw:
        for stream in ("stdout", "stderr"):
            with (raw / f"{path.name}.{stream}.log").open("xb") as dest:
                dest.write(getattr(proc, stream))
    if proc.returncode:
        raise ValueError(f"viewer exited with code {proc.returncode}")
    return proc.stdout


def decode(data):
    encoding = "utf-16" if data.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
    return data.decode(encoding).splitlines()


def measure(args, case, path):
    size, lines, encoding, digest = fixtures.CASES[case]
    verify(path, case)
    running = args.command == "run"
    if running:
        binary = sha256(args.exe)
        data = launch(args.exe, path, args.timeout, args.raw)
        verify(path, case)
    else:
        if args.exit_code != 0:
            raise ValueError("import requires successful viewer exit")
        binary = UNKNOWN
        data = args.log.read_bytes()
    frame, gpu, samples = stats.parse(decode(data))
    if (frame["bytes"], frame["lines"], frame["encoding"]) != (size, lines, encoding):
        raise ValueError("log does not match fixture")
    if gpu and args.gpu and gpu != args.gpu:
        raise ValueError("GPU conflicts with viewer log")
    machine = host() if running else {}
    for key in ("os", "cpu", "logical"):
        machine[key] = getattr(args, key) or machine.get(key, UNKNOWN)
    conditions = {
        "protocol": "Velox M0 --bench", "source": args.command,
        "case": case, "sha256": digest, **frame, **machine,
        "gpu": gpu or args.gpu or UNKNOWN, "storage": args.storage or UNKNOWN,
        "configuration": args.configuration, "compiler": args.compiler or UNKNOWN,
        "runs": stats.RUNS, "warmups": 1, "interval_ms": 30,
    }
    for value in conditions.values():
        if isinstance(value, str) and (not value.strip() or not value.isprintable()):
            raise ValueError("invalid metadata")
    thresholds = {"total": args.present_limit, "index_ms": args.index_limit}
    return {"build": args.build, "executable_sha256": binary,
            "conditions": conditions, "thresholds": thresholds,
            "samples": samples, "summary": metrics.summarize(samples, thresholds)}


def compare_reports(before, after):
    required = {"protocol", "source", "case", "sha256", *stats.CONDITIONS,
                "os", "cpu", "logical", "gpu", "storage", "configuration",
                "compiler", "runs", "warmups", "interval_ms"}
    for report in (before, after):
        c = report["conditions"]
        size, lines, encoding, digest = fixtures.CASES[c["case"]]
        if (c.keys() != required or c["runs"] != stats.RUNS
                or (c["bytes"], c["lines"], c["encoding"], c["sha256"])
                != (size, lines, encoding, digest)
                or c["warmups"] != 1 or c["interval_ms"] != 30
                or c["source"] not in ("run", "import-log")
                or any(not value for value in c.values())
                or c["protocol"] != "Velox M0 --bench"
                or any(set(row) != set(stats.TIMES) for row in report["samples"])
                or set(report["thresholds"]) != {"total", "index_ms"}):
            raise ValueError("unexpected report format")
    return metrics.compare(before, after)


def markdown(report):
    def escape(value):
        return html.escape(str(value)).replace("|", "&#124;").replace("`", "&#96;")

    info = {"build": report["build"], "executable_sha256": report["executable_sha256"],
            **report["conditions"]}
    lines = [f"## {info['case']}", "", "|条件|値|", "|---|---|"]
    lines.extend(f"|{k}|{escape(v)}|" for k, v in info.items())
    lines += ["", "|区間 (ms)|中央値|最大|閾値|超過回数|", "|---|---:|---:|---:|---:|"]
    for name, s in report["summary"].items():
        count = f"{s['over']}/{info['runs']}" if "over" in s else "—"
        lines.append(f"|{name}|{s['median']:.6f}|{s['max']:.6f}|{s.get('threshold','—')}|{count}|")
    return "\n".join(lines)


def save(root, reports):
    root.mkdir(parents=True, exist_ok=False)
    sections = ["# 初回 Present と索引完了", "total は開く操作から最初の本文入り Present 復帰まで。"
                "画面への表示完了は未計測。index_ms は同じ起点から並行する索引完了まで。"
                "run=0 は除外。閾値と等しい値は超過に含めません。"]
    for report in reports:
        case = report["conditions"]["case"]
        sections.append(markdown(report))
        (root / f"{case}.json").write_text(
            json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
            encoding="utf-8")
    with (root / "samples.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(["case", "run", *stats.TIMES])
        for report in reports:
            for n, row in enumerate(report["samples"], 1):
                writer.writerow([report["conditions"]["case"], n, *(row[k] for k in stats.TIMES)])
    with (root / "summary.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(["case", "metric", "median_ms", "max_ms", "threshold_ms", "over", "runs"])
        for report in reports:
            for name, s in report["summary"].items():
                writer.writerow([report["conditions"]["case"], name, f"{s['median']:.6f}",
                                 f"{s['max']:.6f}", s.get("threshold"), s.get("over"), stats.RUNS])
    (root / "report.md").write_text("\n\n".join(sections) + "\n", encoding="utf-8")
    for report in reports:
        print(report["conditions"]["case"])
        for key in ("total", "index_ms"):
            s = report["summary"][key]
            print(f"  {key}: median={s['median']:.6f} ms max={s['max']:.6f} ms "
                  f">{s['threshold']} ms: {s['over']}/{stats.RUNS}")


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    compare = commands.add_parser("compare", help="compare compatible JSON reports")
    compare.add_argument("baseline", type=Path)
    compare.add_argument("current", type=Path)
    for action in ("run", "import-log"):
        sub = commands.add_parser(action)
        sub.add_argument("--out", type=Path, required=True, help="new report directory")
        sub.add_argument("--case", choices=[*fixtures.CASES, "all"] if action == "run"
                         else list(fixtures.CASES), default="100MB.cpp")
        sub.add_argument("--build", required=True, help="tested revision or release ID")
        sub.add_argument("--configuration", required=True, help="e.g. Release or ASan+Tracy")
        for key in ("os", "cpu", "gpu", "compiler"):
            sub.add_argument("--" + key)
        sub.add_argument("--logical", type=int)
        sub.add_argument("--storage", choices=["NVMe", "SATA-SSD", "HDD", "RAM", "network"])
        sub.add_argument("--present-limit", type=float, default=10.0, help="total ms")
        sub.add_argument("--index-limit", type=float, default=10.0, help="index ms")
        if action == "run":
            sub.add_argument("--exe", required=True, type=Path)
            sub.add_argument("--fixtures", type=Path, help="generate if missing, otherwise verify")
            sub.add_argument("--timeout", type=float, default=60.0, help="seconds per process")
            sub.add_argument("--raw", type=Path, help="new, explicit local log directory")
        else:
            sub.add_argument("--log", type=Path, required=True)
            sub.add_argument("--fixture", type=Path, required=True, help="original input file")
            sub.add_argument("--exit-code", type=int, required=True)
    args = parser.parse_args()
    if args.command == "compare":
        reports = [json.loads(p.read_text(encoding="utf-8")) for p in (args.baseline, args.current)]
        for name, delta in compare_reports(*reports).items():
            print(f"{name}: median delta {delta:+.6f} ms")
        return
    if (args.out.exists() or not args.configuration.strip() or not args.build.strip() or not args.build.isprintable()
            or (args.logical is not None and args.logical <= 0)):
        raise ValueError("use a new output directory and valid build metadata")
    for limit in (args.index_limit, args.present_limit):
        if not math.isfinite(limit) or limit <= 0:
            raise ValueError("limits must be positive and finite")
    if args.command == "import-log":
        reports = [measure(args, args.case, args.fixture)]
    else:
        if not math.isfinite(args.timeout) or args.timeout <= 0:
            raise ValueError("timeout must be positive and finite")
        if args.raw:
            args.raw.mkdir(parents=True, exist_ok=False, mode=0o700)
        with tempfile.TemporaryDirectory() as temp:
            base = args.fixtures or Path(temp) / "fixtures"
            if not base.exists():
                fixtures.generate(base)
            cases = fixtures.CASES if args.case == "all" else [args.case]
            reports = [measure(args, case, base / case) for case in cases]
    save(args.out, reports)


if __name__ == "__main__":
    try:
        cli()
    except subprocess.TimeoutExpired:
        sys.exit("measurement failed: viewer timeout")
    except (OSError, ValueError, KeyError, TypeError, OverflowError, AttributeError) as exc:
        sys.exit(f"measurement failed: {exc}")
