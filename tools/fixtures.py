"""Generate deterministic decimal MB fixtures in a new directory."""
import pathlib
import random
import sys

# name: decimal bytes, logical lines, encoding, SHA-256 of the exact file
CASES = {
    "100MB.cpp": (100000000, 2941177, "UTF8",
        "6fbc3ffdb203b9ec07f8473f109303f7f80b75923fef7678022b1a6f818c69d1"),
    "10MB.cpp": (10000000, 294118, "UTF8",
        "cf475508185f6a6c4d0a5e6decd7509045aaf0947664ec9a7c11dbb0e2d70f7d"),
    "1MB.cpp": (1000000, 29412, "UTF8",
        "20d4873b1c4f4f4b197aa203ceb1f7e2733cd235a9b90b5151130f1eaa0f8fb9"),
    "giant.txt": (40000005, 3, "UTF8",
        "9a71651d300c94ba89adf00f9361a0931165216e4360cde4dbff3970d7a752f3"),
    "sjis.txt": (2400, 101, "SJIS",
        "1a620f24023e49424a0d4bc22535b9fec194e5b748900af7ad05e6f404cbfff8"),
}


def generate(root):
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


if __name__ == "__main__":
    generate(pathlib.Path(sys.argv[1]))
