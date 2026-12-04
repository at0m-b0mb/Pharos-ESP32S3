#!/usr/bin/env python3
"""Make the glow behind the keeper: one alpha map, in flash.

    python3 tools/aura/gen_aura.py

writes  components/pharos_ui/img/pharos_aura_img.c   (A8, const)

WHAT IT REPLACES. The aura was seven translucent discs of the verdict colour,
each mixed towards black and stacked so the opacity compounded into a
falloff. Every one was a rounded fill that LVGL masks row by row, and the
middle of the glass was painted seven times: 109 ms of the home page's 327 ms
redraw, measured on the board. See aura_build() in pharos_hud.c.

WHY A PICTURE IS THE SAME THING. Each disc was the verdict colour times a
fraction (its tint) at an opacity; composite seven of those over true black
and what is left at any radius is the verdict colour times ONE fraction. That
fraction is all this file works out - DISCS below is the old table, verbatim -
and an A8 image drawn with a recolour is exactly "this colour, times this
much, here". One pass instead of seven.

WHAT IS DIFFERENT. The seven levels are joined up: each sat on a band 16 px
wide, and here the level is reached at the middle of its band and ramps to
the next. Seven was chosen because the eye stopped finding the steps; now
there are none to find.

SCALE, AND WHY IT IS 1. The map can be stored at one pixel in SCALE and drawn
enlarged, and for a while it was: read-only data used to be copied into PSRAM
at boot (CONFIG_SPIRAM_RODATA), so a const byte was a byte off a heap of
560 KB, and at full size this map broke the screenshot tool. Stored at a
third it was 10 KB - and cost 40 ms a redraw, because an enlarged image goes
through LVGL's transform and a plain one is a masked fill (13 ms). Read-only
data now stays in flash (see sdkconfig.defaults), 90 KB of flash is nothing,
and the map is stored at the size it is drawn. SCALE is kept for the day
that changes back.

THE DITHER, AND WHY A SMOOTH RAMP STILL DREW RINGS. The map is smooth; the
blend is not. LVGL mixes a colour into an RGB565 frame with FIVE bits of
alpha - lv_color_16_16_mix() takes (alpha + 4) >> 3 - so a glow that peaks
at 61 of 255 has eight levels to fall through across 150 px, and each level
is a ring 15 to 20 px wide. They were on the glass in every photograph of
the home page, and worse than plain steps: red, green and blue round
differently at each level, so an amber glow ended in a green rim.

So each pixel is offset by up to half of one blend step (4 of 255) before it
is stored, in a fixed pattern (interleaved gradient noise: even coverage, no
clumps, no visible grid). Neighbouring pixels then land on either side of
each step in proportion to how far the true level is between the two, and
the eye averages them into the ramp that was asked for. It fades out with
the glow, so the black around it stays black. It costs nothing to draw: the
picture is the same size and is blended the same way.

The radius is PS_AURA_R, read from pharos_style.h so the two cannot drift, and
the generated file refuses to compile if it does.
"""
import math
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
STYLE_H = os.path.join(ROOT, "components", "pharos_ui", "include", "pharos_style.h")
OUT_C = os.path.join(ROOT, "components", "pharos_ui", "img", "pharos_aura_img.c")

SCALE = 1   # one stored pixel is SCALE x SCALE on the glass

# (radius, opacity of 255, tint percent) - outermost first, as they were drawn.
DISCS = [(None, 28, 16), (134, 32, 20), (118, 36, 24), (102, 40, 28),
         (86, 44, 33), (70, 48, 38), (54, 52, 44)]


def aura_r():
    m = re.search(r"#define\s+PS_AURA_R\s+(\d+)", open(STYLE_H).read())
    if not m:
        raise SystemExit("gen_aura: PS_AURA_R not found in pharos_style.h")
    return int(m.group(1))


def knots(r_out):
    """(radius, fraction of the verdict colour) at the middle of each band."""
    discs = [(r_out if r is None else r, o, t) for r, o, t in DISCS]
    level = 0.0
    out = []
    for i, (r, opa, tint) in enumerate(discs):
        a = opa / 255.0
        level = level * (1.0 - a) + (tint / 100.0) * a
        inner = discs[i + 1][0] if i + 1 < len(discs) else 0
        out.append(((r + inner) / 2.0, level))
    out.reverse()                       # centre first
    # Flat across the heart of the innermost disc, nothing at the rim.
    core_r, core = out[0]
    return [(0.0, core), (core_r + 19.0, core)] + out[1:] + [(float(r_out), 0.0)]


def level_at(r, ks):
    if r >= ks[-1][0]:
        return 0.0
    for (r0, v0), (r1, v1) in zip(ks, ks[1:]):
        if r <= r1:
            return v0 if r1 == r0 else v0 + (v1 - v0) * (r - r0) / (r1 - r0)
    return 0.0


BLEND_STEP = 8.0   # one level of LVGL's 5-bit mix, in units of A8


def dither(x, y):
    """-0.5 .. 0.5, in a fixed even pattern (interleaved gradient noise)."""
    f = 0.06711056 * x + 0.00583715 * y
    return (52.9829189 * (f - math.floor(f))) % 1.0 - 0.5


def main():
    R = aura_r()
    if (2 * R) % SCALE:
        raise SystemExit("gen_aura: 2 * PS_AURA_R must divide by SCALE")
    size = 2 * R // SCALE
    ks = knots(R)
    c = (size - 1) / 2.0
    px = bytearray()
    for y in range(size):
        for x in range(size):
            r = math.hypot(x - c, y - c) * SCALE
            v = 255.0 * level_at(r, ks)
            # Faded in over the first few levels so nothing is lit where
            # the glow is not.
            v += dither(x, y) * BLEND_STEP * min(1.0, v / 6.0)
            px.append(max(0, min(255, int(round(v)))))
    with open(OUT_C, "w") as f:
        f.write("/* GENERATED by tools/aura/gen_aura.py. Do not edit: change the\n"
                " * script and regenerate.\n"
                " *\n"
                " * The glow behind the keeper, as how much of the verdict colour\n"
                " * belongs at each pixel, at one stored pixel in %d on the glass.\n"
                " * pharos_hud.c draws it with a recolour. */\n"
                "#include \"lvgl.h\"\n"
                "#include \"pharos_style.h\"\n\n"
                "_Static_assert(PS_AURA_R == %d,\n"
                "               \"pharos_aura_img.c is stale: run tools/aura/gen_aura.py\");\n\n"
                % (SCALE, R))
        f.write("static const uint8_t k_aura_px[%d] __attribute__((aligned(4))) = {\n"
                % len(px))
        for i in range(0, len(px), 30):
            f.write("    " + ",".join("%d" % v for v in px[i:i + 30]) + ",\n")
        f.write("};\n\n"
                "const lv_image_dsc_t pharos_aura_img = {\n"
                "    .header = {\n"
                "        .magic = LV_IMAGE_HEADER_MAGIC,\n"
                "        .cf = LV_COLOR_FORMAT_A8,\n"
                "        .w = %d,\n"
                "        .h = %d,\n"
                "        .stride = %d,\n"
                "    },\n"
                "    .data_size = sizeof(k_aura_px),\n"
                "    .data = k_aura_px,\n"
                "};\n" % (size, size, size))
    print("gen_aura: %dx%d drawn x%d, peak %d of 255, %d bytes -> %s"
          % (size, size, SCALE, max(px), len(px), os.path.relpath(OUT_C, ROOT)))
    for r, v in ks:
        print("  r=%5.1f  %.4f" % (r, v))


if __name__ == "__main__":
    main()
