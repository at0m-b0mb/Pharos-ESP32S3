#!/usr/bin/env python3
"""Build the device's type scale from Inter.

    python3 tools/fonts/build_fonts.py            # writes components/pharos_ui/font/
    python3 tools/fonts/build_fonts.py --check    # fails if the committed files are stale

The face is Inter (SIL Open Font License 1.1, assets/fonts/inter/LICENSE.txt):
the text cut at Medium for everything that is read, the display cut at
SemiBold for titles and the verdict word. Six sizes, the same six the layout
has always used (PS_TYPE_PX in pharos_style.c), so nothing moves vertically -
Inter's ascent and descent are within a thousandth of an em of the face this
replaces.

THREE THINGS ARE DONE TO THE FONT BEFORE IT IS CONVERTED, each because a
bitmap font cannot ask for an OpenType feature at draw time:

  1. Digits are the TABULAR ones (the `tnum` feature, baked into the
     character map). A clock, a percentage and a count all change while they
     are being looked at; with proportional digits a centred "09:41" shifts
     sideways every time a 1 becomes a 2.

  2. U+2236 is the RAISED colon (the `case` feature's colon). A colon between
     digits belongs at the middle of the digits, not on the baseline; the
     clock uses this one.

  3. The three LVGL symbols the interface uses (charge, USB, mute) are merged
     in from Font Awesome Free at their LVGL code points, so a symbol in a
     string still draws.

The converter is lv_font_conv (npm), pinned below. Give its path with --conv,
or leave it out and npx fetches that version.
"""
import argparse
import filecmp
import os
import shutil
import subprocess
import sys
import tempfile

from fontTools.ttLib import TTFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
SRC = os.path.join(REPO, "assets", "fonts", "inter")
OUT = os.path.join(REPO, "components", "pharos_ui", "font")
SYMBOLS = os.path.join(REPO, "managed_components", "lvgl__lvgl", "scripts",
                       "built_in_font", "FontAwesome5-Solid+Brands+Regular.woff")
CONV_VERSION = "1.5.3"

TEXT = "Inter-Medium.ttf"
DISPLAY = "InterDisplay-SemiBold.ttf"

# What a line of the interface can contain. ASCII; the punctuation a typeset
# line uses in place of typewriter marks; and Latin-1 with Latin Extended-A at
# the sizes a network or device NAME is drawn in, because a name is somebody's
# language and a box in place of an accent is a fault.
ASCII = "0x20-0x7E"
PUNCT = ",".join(hex(c) for c in (
    0x00A0,  # no-break space
    0x00B0,  # degree
    0x00B1,  # plus-minus
    0x00B7,  # middle dot: the separator
    0x00D7,  # multiplication sign
    0x2013,  # en dash
    0x2014,  # em dash
    0x2018, 0x2019, 0x201C, 0x201D,  # quotes
    0x2022,  # bullet
    0x2026,  # ellipsis
    0x2039, 0x203A,  # single guillemets: the chevrons
    0x2190, 0x2191, 0x2192, 0x2193,  # arrows
    0x2236,  # the raised colon (see 2 above)
    0x2713,  # check mark
))
LATIN = "0xA1-0x17F"
# LV_SYMBOL_CHARGE, LV_SYMBOL_USB, LV_SYMBOL_MUTE
ICONS = "0xF0E7,0xF287,0xF026"

# name, px, source cut, extra ranges
SCALE = (
    ("pharos_font_14", 14, TEXT, (LATIN,)),
    ("pharos_font_16", 16, TEXT, (LATIN,)),
    ("pharos_font_20", 20, TEXT, (LATIN,)),
    ("pharos_font_28", 28, DISPLAY, (LATIN,)),
    ("pharos_font_36", 36, DISPLAY, ()),
    ("pharos_font_48", 48, DISPLAY, ()),
)


def feature_map(font, tag):
    """glyph -> glyph for a single-substitution feature."""
    gsub = font["GSUB"].table
    out = {}
    for rec in gsub.FeatureList.FeatureRecord:
        if rec.FeatureTag != tag:
            continue
        for idx in rec.Feature.LookupListIndex:
            for sub in gsub.LookupList.Lookup[idx].SubTable:
                sub = getattr(sub, "ExtSubTable", sub)
                out.update(getattr(sub, "mapping", {}))
    return out


def prepare(src, dst):
    """Write a copy of `src` with the features this interface needs baked in."""
    font = TTFont(src)
    tnum = feature_map(font, "tnum")
    case = feature_map(font, "case")
    # Worked out once from the font's own map: its subtables can share one
    # dictionary, so remapping while reading would meet its own output.
    best = font.getBestCmap()
    remap = {}
    for cp in range(ord("0"), ord("9") + 1):
        if best.get(cp) not in tnum:
            sys.exit(f"{os.path.basename(src)}: no tabular form of {chr(cp)}")
        remap[cp] = tnum[best[cp]]
    if best.get(ord(":")) not in case:
        sys.exit(f"{os.path.basename(src)}: no raised colon")
    remap[0x2236] = case[best[ord(":")]]
    for table in font["cmap"].tables:
        if table.isUnicode():
            table.cmap.update(remap)
    font.save(dst)


def convert(conv, name, px, ttf, extra, out_path):
    cmd = list(conv) + [
        "--size", str(px), "--bpp", "4", "--format", "lvgl", "--no-compress",
        "--lv-include", "lvgl.h", "--lv-font-name", name,
        "--font", ttf, "-r", ASCII, "-r", PUNCT,
    ]
    for r in extra:
        cmd += ["-r", r]
    cmd += ["--font", SYMBOLS, "-r", ICONS, "-o", out_path]
    subprocess.run(cmd, check=True)
    # The converter writes its own command line into the file's header, with
    # this machine's temporary paths in it. Keep the header reproducible.
    with open(out_path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    for i, line in enumerate(lines[:12]):
        if line.startswith(" * Opts:"):
            lines[i] = (" * Opts: see tools/fonts/build_fonts.py "
                        f"(lv_font_conv {CONV_VERSION})")
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--conv", help="path to the lv_font_conv script")
    ap.add_argument("--check", action="store_true",
                    help="build to a scratch directory and compare")
    args = ap.parse_args()

    if not os.path.exists(SYMBOLS):
        sys.exit("the LVGL component is not fetched yet (run idf.py reconfigure): "
                 + SYMBOLS)
    conv = (["node", args.conv] if args.conv
            else ["npx", "--yes", f"lv_font_conv@{CONV_VERSION}"])

    with tempfile.TemporaryDirectory() as tmp:
        cuts = {}
        for cut in (TEXT, DISPLAY):
            cuts[cut] = os.path.join(tmp, cut)
            prepare(os.path.join(SRC, cut), cuts[cut])

        target = os.path.join(tmp, "out") if args.check else OUT
        os.makedirs(target, exist_ok=True)
        stale = []
        for name, px, cut, extra in SCALE:
            path = os.path.join(target, name + ".c")
            convert(conv, name, px, cuts[cut], extra, path)
            if args.check:
                committed = os.path.join(OUT, name + ".c")
                if not (os.path.exists(committed)
                        and filecmp.cmp(path, committed, shallow=False)):
                    stale.append(name + ".c")
            else:
                print(f"{name}.c  {os.path.getsize(path) // 1024} KB")
        if stale:
            sys.exit("stale, rebuild with tools/fonts/build_fonts.py: "
                     + ", ".join(stale))
    if args.check:
        print("fonts: the committed files match their sources")


if __name__ == "__main__":
    main()
