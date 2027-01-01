#!/usr/bin/env python3
"""Makes the fonts of the window, src/gui/fonts/, from their released files.

Each font keeps only the characters the window draws: text and code keep the Latin and
Greek letters, Lucide keeps the icons that src/gui/kt_theme.h lists. Inter's digits all
get one width, so that a number does not jump while it changes.

Usage: python3 scripts/make_gui_fonts.py    (needs fonttools: pip install fonttools)
"""

import io
import pathlib
import re
import tarfile
import urllib.request
import zipfile

from fontTools import subset
from fontTools.ttLib import TTFont

INTER = "https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip"
MONO = "https://github.com/JetBrains/JetBrainsMono/releases/download/v2.304/JetBrainsMono-2.304.zip"
LUCIDE = "https://registry.npmjs.org/lucide-static/-/lucide-static-1.98.0.tgz"

ROOT = pathlib.Path(__file__).resolve().parent.parent
FONTS = ROOT / "src/gui/fonts"
TEXT = ("0020-007E 00A0-017F 0370-03FF 2010-2015 2018-201E 2022 2026 2039-203A 2190-2193 "
        "2212 2248 2260-2265")


def get_characters(ranges):
    for part in ranges.split():
        first, _, last = part.partition("-")
        yield from range(int(first, 16), int(last or first, 16) + 1)


def get_icons():
    return [int(code, 16) for code in
            re.findall(r"= 0x(e[0-9a-f]{3})", (ROOT / "src/gui/kt_theme.h").read_text())]


def get_archive(url):
    with urllib.request.urlopen(url) as reply:
        return io.BytesIO(reply.read())


def write_font(name, data, characters, same_width_digits=False):
    font = TTFont(io.BytesIO(data))
    if same_width_digits:
        names = {digit: font.getBestCmap()[digit] + ".tf" for digit in map(ord, "0123456789")}
        for table in font["cmap"].tables:
            table.cmap.update(names)
    for layout_rules in ("GSUB", "GPOS", "GDEF"):
        if layout_rules in font:
            del font[layout_rules]
    cutter = subset.Subsetter(subset.Options(hinting=False, notdef_outline=True))
    cutter.populate(unicodes=characters)
    cutter.subset(font)
    font.save(FONTS / name)
    print(f"{name}: {(FONTS / name).stat().st_size} bytes")


def main():
    FONTS.mkdir(exist_ok=True)
    text = list(get_characters(TEXT))
    with zipfile.ZipFile(get_archive(INTER)) as inter:
        for weight in ("Medium", "SemiBold"):
            write_font(f"Inter-{weight}.ttf", inter.read(f"extras/ttf/Inter-{weight}.ttf"), text,
                       same_width_digits=True)
        (FONTS / "LICENSE-Inter.txt").write_bytes(inter.read("LICENSE.txt"))
    with zipfile.ZipFile(get_archive(MONO)) as mono:
        write_font("JetBrainsMono-Regular.ttf", mono.read("fonts/ttf/JetBrainsMono-Regular.ttf"),
                   text)
        (FONTS / "LICENSE-JetBrainsMono.txt").write_bytes(mono.read("OFL.txt"))
    with tarfile.open(fileobj=get_archive(LUCIDE)) as lucide:
        write_font("Lucide.ttf", lucide.extractfile("package/font/lucide.ttf").read(), get_icons())
        (FONTS / "LICENSE-Lucide.txt").write_bytes(lucide.extractfile("package/LICENSE").read())


if __name__ == "__main__":
    main()
