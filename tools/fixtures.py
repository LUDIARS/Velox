"""Generate deterministic decimal MB fixtures in a new directory."""
import pathlib
import random
import sys

root = pathlib.Path(sys.argv[1])
root.mkdir(parents=True)
rng = random.Random(20261216)
for mb in (1, 10, 100):
    remaining = mb * 1_000_000
    with (root / f"{mb}MB.cpp").open("wb") as out:
        while remaining:
            line = f"int sample_{rng.getrandbits(32):08x} = 0x{rng.getrandbits(32):08x};\n".encode()
            out.write(line[:remaining])
            remaining -= min(remaining, len(line))
(root / "giant.txt").write_bytes(b"A" * 40_000_000 + b"\nend\n")
(root / "sjis.txt").write_bytes(("日本語の表示テスト 123\r\n" * 100).encode("shift_jis"))
