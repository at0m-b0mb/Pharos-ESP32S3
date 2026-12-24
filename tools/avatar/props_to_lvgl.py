#!/usr/bin/env python3
"""Turn the prop renders into the LVGL images the item card shows.

    python3 tools/avatar/props_to_lvgl.py

reads   assets/avatar/props/<prop>.png            (RGBA, from build_props.py)
writes  components/pharos_ui/img/pharos_prop_img.c    (RGB565A8, const, in flash)
        assets/avatar/props_sheet.png             (every prop at device size)

Same pixel format and the same reasons as to_lvgl.py: RGB565A8 because the
panel is 16-bit and the alpha plane keeps the soft edge on true black; const
so it costs flash and not one byte of internal RAM. Each prop is cropped to
its own box and fitted into a square, so a tall handheld and a wide drone
both fill the same PH_PROP_W x PH_PROP_H tile at the keeper's side.
"""
import os
import re
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
RENDER = os.path.join(ROOT, "assets", "avatar", "props")
OUT_C = os.path.join(ROOT, "components", "pharos_ui", "img", "pharos_prop_img.c")
SHEET = os.path.join(ROOT, "assets", "avatar", "props_sheet.png")
HALO_H = os.path.join(ROOT, "components", "pharos_ui", "include", "pharos_halo.h")

# In ph_prop_t order, after PH_PROP_NONE. The enum is the contract: a prop
# added here without its PH_PROP_ line, or the other way round, fails below.
PROPS = ["camera", "bodycam", "platecam", "glasses", "drone", "tag",
         "flipper", "pwnagotchi", "toolbox", "attack", "leak",
         "deauth", "twin", "flood", "karma", "jam", "harvest", "changed",
         "whisper", "tamper", "spam",
         "census", "ward", "roster", "spectrum", "locate",
         "system", "survey", "ring", "aegis", "footprint"]

BAYER4 = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def header_int(name):
    src = open(HALO_H).read()
    m = re.search(r"#define\s+%s\s+(\d+)" % name, src)
    if not m:
        sys.exit("props_to_lvgl: %s not found in pharos_halo.h" % name)
    return int(m.group(1))


def header_enum():
    src = open(HALO_H).read()
    body = re.search(r"typedef enum \{(.*?)\} ph_prop_t;", src, re.S)
    if not body:
        sys.exit("props_to_lvgl: ph_prop_t not found in pharos_halo.h")
    names = re.findall(r"PH_PROP_([A-Z]+)", body.group(1))
    return [n.lower() for n in names if n not in ("NONE", "N")]


def fit_square(im, size, name):
    """Crop to the prop's own box, pad to square, downsample premultiplied
    (straight RGBA averages transparent black into the edge: a dark fringe)."""
    b = im.getchannel("A").point(lambda a: 255 if a > 4 else 0).getbbox()
    if b is None:
        # Blender can write an empty frame (a GPU hiccup, a prop function
        # that builds nothing); PIL returns None and the unpack below would
        # die naming neither the prop nor the cause.
        sys.exit("props_to_lvgl: %s.png is blank - re-render it "
                 "(make -C tools/avatar props PROPS=%s)" % (name, name))
    x0, y0, x1, y1 = b
    bw, bh = x1 - x0, y1 - y0
    side = max(bw, bh)
    pad = max(2, side // 40)
    side += 2 * pad
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    crop = im.crop((round(cx - side / 2), round(cy - side / 2),
                    round(cx + side / 2), round(cy + side / 2)))
    pm = crop.convert("RGBa")
    return pm.resize((size, size), Image.LANCZOS).convert("RGBA")


def to_rgb565a8(im):
    w, h = im.size
    px = im.load()
    rgb = bytearray()
    alpha = bytearray()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            d = (BAYER4[y & 3][x & 3] + 0.5) / 16.0
            r5 = min(31, int(r / 255.0 * 31 + d))
            g6 = min(63, int(g / 255.0 * 63 + d))
            b5 = min(31, int(b / 255.0 * 31 + d))
            v = (r5 << 11) | (g6 << 5) | b5
            if a == 0:
                v = 0
            rgb += bytes((v & 0xFF, v >> 8))
            alpha.append(a)
    return bytes(rgb) + bytes(alpha)


def c_array(name, data):
    lines = []
    for i in range(0, len(data), 16):
        lines.append("    " + ", ".join("0x%02x" % b for b in data[i:i + 16]) + ",")
    return ("static const uint8_t %s[%d] __attribute__((aligned(4))) = {\n%s\n};\n"
            % (name, len(data), "\n".join(lines)))


def emit(out, name, im):
    data = to_rgb565a8(im)
    w, h = im.size
    out.append(c_array("k_prop_%s_px" % name, data))
    out.append(
        "static const lv_image_dsc_t k_prop_%s = {\n"
        "    .header = {\n"
        "        .magic = LV_IMAGE_HEADER_MAGIC,\n"
        "        .cf = LV_COLOR_FORMAT_RGB565A8,\n"
        "        .w = %d,\n"
        "        .h = %d,\n"
        "        .stride = %d,\n"
        "    },\n"
        "    .data_size = sizeof(k_prop_%s_px),\n"
        "    .data = k_prop_%s_px,\n"
        "};\n\n" % (name, w, h, w * 2, name, name))
    return len(data)


def main():
    w = header_int("PH_PROP_W")
    h = header_int("PH_PROP_H")
    if w != h:
        sys.exit("props_to_lvgl: PH_PROP_W and PH_PROP_H must match (square tiles)")
    if header_enum() != PROPS:
        sys.exit("props_to_lvgl: ph_prop_t in pharos_halo.h is %s, this script has %s"
                 % (header_enum(), PROPS))
    out = [
        "/* GENERATED by tools/avatar/props_to_lvgl.py from assets/avatar/props/.\n"
        " * Do not edit: change tools/avatar/build_props.py and regenerate.\n"
        " *\n"
        " * The things the keeper finds, each at %dx%d for the item card.\n"
        " * RGB565A8 and const, so they live in flash and cost no internal RAM. */\n" % (w, h),
        "#include \"lvgl.h\"\n#include \"pharos_halo.h\"\n#include \"pharos_keeper.h\"\n\n",
        "/* The tile size these pixels were made for. If PH_PROP_W/H move in\n"
        " * pharos_halo.h this file is stale, and the build says so. */\n"
        "_Static_assert(PH_PROP_W == %d && PH_PROP_H == %d,\n"
        "               \"pharos_prop_img.c is stale: run tools/avatar/props_to_lvgl.py\");\n\n"
        % (w, h),
    ]
    sheet = Image.new("RGB", (len(PROPS) * (w * 2 + 12) + 12, h * 2 + 24), (0, 0, 0))
    total = 0
    for i, n in enumerate(PROPS):
        p = os.path.join(RENDER, n + ".png")
        if not os.path.exists(p):
            sys.exit("props_to_lvgl: missing %s - run build_props.py first" % p)
        small = fit_square(Image.open(p).convert("RGBA"), w, n)
        total += emit(out, n, small)
        bg = Image.new("RGBA", small.size, (0, 0, 0, 255))
        bg.alpha_composite(small)
        sheet.paste(bg.convert("RGB").resize((w * 2, h * 2), Image.NEAREST),
                    (12 + i * (w * 2 + 12), 12))
    out.append("const lv_image_dsc_t *pharos_prop_image(ph_prop_t p)\n{\n"
               "    static const lv_image_dsc_t *const k_table[PH_PROP_N] = {\n")
    for n in PROPS:
        out.append("        [PH_PROP_%s] = &k_prop_%s,\n" % (n.upper(), n))
    out.append("    };\n    return ((unsigned)p < PH_PROP_N) ? k_table[p] : NULL;\n}\n")
    open(OUT_C, "w").write("".join(out))
    sheet.save(SHEET)
    print("props_to_lvgl: %d props at %dx%d, %d bytes of flash -> %s" %
          (len(PROPS), w, h, total, os.path.relpath(OUT_C, ROOT)))


if __name__ == "__main__":
    main()
