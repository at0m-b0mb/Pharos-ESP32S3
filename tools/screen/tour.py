#!/usr/bin/env python3
"""Make the README's pictures of the interface from photographs of the panel.

    python3 tools/screen/tour.py <dir of captures> home attacked found finding settings

Takes captures written by grab.py (466 x 466, named <page>.png) and writes

    assets/screens/tour.png          the pages side by side
    assets/branding/pharos_tour.gif  the same pages, one after another

Nothing is drawn here but the frame around each page: a thin ring where the
edge of the glass is. Every pixel inside it is what the device rendered.
"""
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
PANEL = 466
BEZEL = 14          # black beyond the glass, each side
RING = (38, 44, 48)  # the edge of the glass
GAP = 22
GIF_PX = 300
GIF_MS = 1800


def framed(path):
    """One capture on true black with the edge of the glass marked."""
    shot = Image.open(path).convert("RGB")
    if shot.size != (PANEL, PANEL):
        sys.exit(f"{path}: {shot.size[0]}x{shot.size[1]}, not a panel capture")
    side = PANEL + 2 * BEZEL
    # Drawn at four times the size and reduced, so the ring is smooth.
    big = Image.new("RGB", (side * 4, side * 4), (0, 0, 0))
    ImageDraw.Draw(big).ellipse(
        [(BEZEL - 3) * 4, (BEZEL - 3) * 4,
         (side - BEZEL + 3) * 4 - 1, (side - BEZEL + 3) * 4 - 1],
        outline=RING, width=8)
    out = big.resize((side, side), Image.LANCZOS)
    # Only the round glass is the device's; its corners are not lit.
    mask = Image.new("L", (PANEL * 4, PANEL * 4), 0)
    ImageDraw.Draw(mask).ellipse([0, 0, PANEL * 4 - 1, PANEL * 4 - 1], fill=255)
    out.paste(shot, (BEZEL, BEZEL), mask.resize((PANEL, PANEL), Image.LANCZOS))
    return out


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, pages = sys.argv[1], sys.argv[2:]
    frames = [framed(os.path.join(src, p + ".png")) for p in pages]
    side = frames[0].size[0]

    strip = Image.new("RGB", (len(frames) * side + (len(frames) + 1) * GAP,
                              side + 2 * GAP), (0, 0, 0))
    for i, f in enumerate(frames):
        strip.paste(f, (GAP + i * (side + GAP), GAP))
    strip_path = os.path.join(REPO, "assets", "screens", "tour.png")
    strip.save(strip_path, optimize=True)

    small = [f.resize((GIF_PX, GIF_PX), Image.LANCZOS) for f in frames]
    gif_path = os.path.join(REPO, "assets", "branding", "pharos_tour.gif")
    small[0].save(gif_path, save_all=True, append_images=small[1:],
                  duration=GIF_MS, loop=0, optimize=True)
    for p in (strip_path, gif_path):
        print(f"{os.path.relpath(p, REPO)}  {os.path.getsize(p) // 1024} KB")


if __name__ == "__main__":
    main()
