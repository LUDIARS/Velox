"""Run with the built viewer and a working Vulkan display."""
import pathlib
import subprocess
import sys
import tempfile

viewer = pathlib.Path(sys.argv[1]).resolve()
stats = pathlib.Path(__file__).resolve().parents[1] / "tools" / "stats.py"


def check(log, valid):
    result = subprocess.run([sys.executable, stats], input=log, text=True,
                            capture_output=True, timeout=10)
    if (result.returncode == 0) != valid:
        sys.exit(f"unexpected stats result {result}")


with tempfile.TemporaryDirectory() as folder:
    path = pathlib.Path(folder) / "screen.txt"
    for data in (b"", b"   \r\n" * 32 + b"later", b"V\n"):
        path.write_bytes(data)
        run = subprocess.run([viewer, path, "--bench"], capture_output=True,
                             text=True, timeout=60)
        if data != b"V\n":
            if not run.returncode or "benchmark requires text" not in run.stderr:
                sys.exit("expected explicit rejection of blank first screen")
            print("rejected blank first screen, bytes", len(data))
            continue
        log = run.stdout
        if run.returncode or log.count(" text=1 ") != 21:
            sys.exit("expected exactly one text glyph per frame")
        check(log, True)
        for old, new in [("text=1", "text=0"), ("width=", "width=0 ignored="),
                         ("optimal=1", "optimal=0"), ("queued=1", "queued=0"),
                         ("images=", "images=0 ignored="), ("run=1 ", "run=0 "),
                         ("benchmark complete", "")]:
            check(log.replace(old, new, 1), False)
        print("valid warm-up + 20 opens accepted, seven invalid logs rejected")
