"""できあがった velox を実際のウィンドウで動かし、計測の記録が最後まで正しく出ることを確かめる。"""
import pathlib
import subprocess
import sys
import tempfile

viewer = pathlib.Path(sys.argv[1]).resolve()
stats = pathlib.Path(__file__).resolve().parents[1] / "tools" / "stats.py"


def run(*args):
    result = subprocess.run([viewer, *args], capture_output=True, text=True, encoding="utf-8", timeout=120)
    if result.returncode:
        sys.exit(f"velox が {result.returncode} で終わりました\n{result.stdout}\n{result.stderr}")
    return result.stdout


def check(log, valid):
    result = subprocess.run([sys.executable, stats], input=log, text=True, capture_output=True, timeout=10)
    if (result.returncode == 0) != valid:
        sys.exit(f"stats.py の判定が違います: {result}")


with tempfile.TemporaryDirectory() as folder:
    path = pathlib.Path(folder) / "screen.txt"
    for name, data in (("空のファイル", b""), ("短いファイル", "漢字 abc\n".encode() * 100)):
        path.write_bytes(data)
        log = run(path, "--bench")
        if data:
            check(log, True)
            for old, new in (("optimal=1", "optimal=0"), ("images=", "images=0 ignored="), ("run=1 ", "run=0 "), ("benchmark complete", "")):
                check(log.replace(old, new, 1), False)
        print(f"{name}: 開く計測が最後まで動いた")
    # 途中から描く量が大きく増えるファイルで、描くための場所の作り直しも通す。
    dense = pathlib.Path(folder) / "dense.txt"
    dense.write_bytes(b"a\n" * 3000 + (b"abcdefgh" * 25 + b"\n") * 3000)
    if "benchmark complete" not in run(dense, "--bench-keys"):
        sys.exit("描く量が増えるファイルで、計測が途中で終わりました")
    big = pathlib.Path(folder) / "big.txt"
    big.write_bytes(b"0123456789abcdef 0123456789abcdef\n" * 3_000_000)
    for _ in range(3):
        lines = run(big, "--bench-start").splitlines()
        # 最初の画面は、GPU の用意が済むのを待たずに出る。
        phases = [line.split()[1].removeprefix("name=") for line in lines if line.startswith("phase ")]
        if phases.index("first_present") > phases.index("gpu_ready"):
            sys.exit(f"最初の画面が GPU の用意を待っています: {phases}")
        start = next(line for line in lines if line.startswith("start "))
        print(start)
        print("  " + " ".join("=".join(part.split("=")[1] for part in line.split()[1:]) for line in lines if line.startswith("phase ")))
        values = dict(field.split("=") for field in start.split()[1:])
        if not 0 < float(values["first_present_ms"]) < 60_000 or float(values["idle_mb"]) <= 0:
            sys.exit(f"起動の計測の値が違います: {start}")
        # Windows ではマップしたまま使うので、開いて増えるメモリーは 50MB 以内のはず。
        if sys.platform == "win32" and float(values["added_mb"]) > 50:
            sys.exit(f"100MB を開いて増えたメモリーが多すぎます: {start}")
    counted = [line for line in run(big, "--bench-index").splitlines() if line.startswith("plan ")]
    print(*counted, sep="\n")
    if len({line.split("lines=")[1].split()[0] for line in counted}) != 1:
        sys.exit("数え方で行数が変わりました")
    keys = run(path, "--bench-keys")
    if keys.count("keys case=") != 6 or "benchmark complete" not in keys:
        sys.exit(f"キー入力の計測が途中で終わりました\n{keys}")
    if path.read_bytes() != data:
        sys.exit("計測がファイルを書き換えました")
    print("キー入力の計測が最後まで動き、ファイルは変わらない")
