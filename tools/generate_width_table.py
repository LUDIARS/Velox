"""文字の幅の表 (src/base/width_table.inc) を Python の unicodedata から作る。"""
import pathlib
import sys
import unicodedata


def ranges(match):
    found, start = [], None
    for code in range(0x110001):
        hit = code < 0x110000 and match(chr(code))
        if hit and start is None:
            start = code
        elif not hit and start is not None:
            found.append((start, code - 1))
            start = None
    return found


def table(name, items):
    rows = ["    " + " ".join(f"{{0x{a:X}, 0x{b:X}}}," for a, b in items[i:i + 4]) for i in range(0, len(items), 4)]
    return f"constexpr CodepointRange {name}[] = {{\n" + "\n".join(rows) + "\n};\n"


wide = ranges(lambda c: unicodedata.east_asian_width(c) in "WF")
extend = ranges(lambda c: (unicodedata.category(c) in ("Mn", "Me", "Cf") and ord(c) != 0xAD)
                or 0x1F3FB <= ord(c) <= 0x1F3FF)
extend_set = extend
wide = [(a, b) for a, b in wide]
out = pathlib.Path(sys.argv[1])
out.write_text(f"// tools/generate_width_table.py が Unicode {unicodedata.unidata_version} から作った表。手で直さない。\n"
               + table("kWide", wide) + "\n" + table("kExtending", extend_set), encoding="utf-8")
