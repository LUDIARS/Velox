"""Offline unit and CLI tests. No GPU or network required."""
import copy
import csv
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
import fixtures
import measure
import metrics
import stats


def example():
    lines = []
    for i in range(21):
        lines.append(
            f"open run={i} bytes=2400 encoding=SJIS estimate=101 dispatch=0 prepare=0 "
            f"mmap=0 encoding_ms=0 split=0 glyph=0 submit=0 present=0.1 "
            f"total={999 if not i else i} acquire=0 text=384 width=1000 height=736 "
            "image=0 images=3 optimal=1 queued=1")
        lines.append(f"index run={i} lines=101 index_ms={888 if not i else 10}")
    return "\r\n".join([*lines, "benchmark complete", ""])


class Measurements(unittest.TestCase):
    def test_adapter_and_independent_summary(self):
        _, _, rows = stats.parse(example().splitlines())
        result = metrics.summarize(rows, {"total": 10, "index_ms": 10})
        self.assertEqual(len(rows), 20)
        self.assertEqual(result["total"], dict(median=10.5, max=20, threshold=10, over=10))
        self.assertEqual(result["index_ms"]["over"], 0)
        self.assertEqual(result["index_ms"]["max"], 10)
        self.assertEqual(metrics.summarize([{"other": 2}], {})["other"]["median"], 2)

    def test_invalid_records(self):
        log = example()
        for old, new in [
            ("run=1 ", "run=0 "), ("run=3 ", "run=7 "), ("index run=2 ", ""),
            ("text=384", "text=0"), ("width=1000", "width=0"), ("image=0", "image=3"),
            ("optimal=1", "optimal=0"), ("queued=1", "queued=0"), ("images=3", "images=2"),
            ("total=999", "total=nan"), ("total=999", "total=-1"), ("total=999", "total=0"),
            ("total=999", "total=1 total=2"), ("total=999", "total=x"), ("total=999", ""),
            ("benchmark complete", ""), ("benchmark complete", "benchmark complete\nbenchmark complete"),
            ("benchmark complete", "benchmark complete\nopen run=21"), ("lines=101", "lines=100"),
            ("encoding=SJIS", "encoding=UTF8"), ("open run=0", "bogus run=0"),
        ]:
            with self.subTest(old=old, new=new), self.assertRaises(ValueError):
                stats.parse(log.replace(old, new, 1).splitlines())
        with self.assertRaises(ValueError):
            stats.parse(log.splitlines()[:20])

    def test_process(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "a & b.txt"
            path.touch()
            exe = Path(sys.executable)
            with patch("measure.subprocess.run") as run:
                run.return_value = subprocess.CompletedProcess([], 3, example().encode(), b"")
                with self.assertRaises(ValueError):
                    measure.launch(exe, path, 12.5, None)
                self.assertFalse(run.call_args.kwargs["shell"])
                self.assertEqual(run.call_args.kwargs["timeout"], 12.5)
                self.assertEqual(run.call_args.args[0], [str(exe.resolve()), str(path.resolve()), "--bench"])
                self.assertEqual(list(Path(d).iterdir()), [path])
                run.side_effect = subprocess.TimeoutExpired([], 1)
                with self.assertRaises(subprocess.TimeoutExpired):
                    measure.launch(exe, path, 1, None)

    def test_windows_log_and_comparisons(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            fixture = root / "sjis.txt"
            fixture.write_bytes(("日本語の表示テスト 123\r\n" * 100).encode("shift_jis"))
            log = root / "warm.log"
            log.write_bytes(example().encode("utf-16"))
            out = root / "report"
            args = [sys.executable, "-B", str(TOOLS / "measure.py"), "import-log",
                    "--log", str(log), "--fixture", str(fixture), "--case", fixture.name,
                    "--build", "synthetic", "--configuration", "Release", "--out", str(out),
                    "--exit-code"]
            failure = subprocess.run([*args, "1"], capture_output=True, timeout=10)
            self.assertNotEqual(failure.returncode, 0)
            self.assertFalse(out.exists())
            subprocess.run([*args, "0"], check=True, capture_output=True, timeout=10)
            with (out / "samples.csv").open(newline="") as stream:
                self.assertEqual(len(list(csv.DictReader(stream))), 20)
            report = json.loads((out / "sjis.txt.json").read_text(encoding="utf-8"))
            self.assertEqual(report["conditions"]["os"], "未確認")
            with self.assertRaises(ValueError):
                measure.compare_reports(report, report)
            report["conditions"].update(cpu="A", gpu="B", logical=8, os="Windows",
                                        compiler="MSVC", storage="NVMe")
            self.assertEqual(measure.compare_reports(report, report)["total"], 0)
            for key in report["conditions"]:
                modified = copy.deepcopy(report)
                modified["conditions"][key] = "different"
                with self.subTest(key=key), self.assertRaises((ValueError, KeyError)):
                    measure.compare_reports(report, modified)
            modified = copy.deepcopy(report)
            modified["thresholds"]["total"] = 11
            with self.assertRaises(ValueError):
                measure.compare_reports(report, modified)

    def test_fixture_digest(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "fake"
            for size in (0, fixtures.CASES["sjis.txt"][0]):
                path.write_bytes(b"x" * size)
                with self.assertRaises(ValueError):
                    measure.verify(path, "sjis.txt")


if __name__ == "__main__":
    unittest.main()
