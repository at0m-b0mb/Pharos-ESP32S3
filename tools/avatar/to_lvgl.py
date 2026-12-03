#!/usr/bin/env python3
"""Turn the keeper renders into LVGL images the firmware links in.

    python3 tools/avatar/to_lvgl.py

reads   assets/avatar/render/<mood>.png      (RGBA, from build_avatar.py)
writes  components/pharos_ui/img/pharos_keeper_img_<style>.c  (RGB565A8, const, in flash):
        every mood at PH_KEEPER_W x _H, the hello again at PH_KEEPER_BIG_*
        assets/avatar/keeper_sheet.png       (every mood at device size, on black)

WHY RGB565A8 AND WHY IN FLASH. The panel is 16-bit, so RGB565 is what the
pixels become anyway, and the separate A8 plane keeps the soft edge against
true black that makes the keeper look like an object rather than a sticker.
The arrays are `const`, so they stay in flash and are read through the cache:
not one byte of internal RAM, which on this board belongs to the radio (the
HALO rewrite starved Wi-Fi of DMA RAM once already - see pharos_bsp.c).

ONE CROP FOR EVERY MOOD. The box is the union of every render's bounding box,
so switching mood never moves the keeper. Cropping each mood to its own box
made the sleepy one - which leans - jump sideways when it woke up.

The sprite height is fixed by the home face's geometry, not by taste: see
PH_KEEPER_H in pharos_halo.h, which this script reads so the two cannot drift.
"""
import os
import re
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
# Two keepers ship: v1 the lantern (assets/avatar/render), v2 the lighthouse
# (assets/avatar/render_v2). One generated file each; pharos_keeper.c picks.
STYLE = sys.argv[1] if len(sys.argv) > 1 else "v2"
if STYLE not in ("v1", "v2"):
    sys.exit("to_lvgl: style is v1 or v2")
RENDER = os.path.join(ROOT, "assets", "avatar",
                      "render" if STYLE == "v1" else "render_v2")
OUT_C = os.path.join(ROOT, "components", "pharos_ui", "img",
                     "pharos_keeper_img_%s.c" % STYLE)
SHEET = os.path.join(ROOT, "assets", "avatar", "keeper_sheet_%s.png" % STYLE)
HALO_H = os.path.join(ROOT, "components", "pharos_ui", "include", "pharos_halo.h")

# Order is irrelevant to correctness - the table is written with designated
# initialisers - but it is the order the sheet is drawn in.
MOODS = ["calm", "blink", "happy", "curious", "wary", "alarm", "sleepy",
         "look_l", "look_r", "alarm_flash",
         "listen_a", "listen_b", "beam_l", "beam_r", "sparkle",
         "tea_a", "tea_b", "read_a", "read_b", "radar_a", "radar_b",
         "cheer_a", "cheer_b", "sleepy_z1", "sleepy_z2", "wary_b", "curious_b",
         "look_up"]
# The drawer's card pictures, one per detector family, in ph_domain_t order.
# Bluetooth is the headphones the keeper already listens on.
FAMILY = [("WIFI", "dom_wifi"), ("BLE", "listen_b"), ("RF", "dom_rf"),
          ("AUDIO", "dom_audio"), ("NET", "dom_net"), ("AIR", "dom_air"),
          ("TRAIN", "dom_train"), ("SYSTEM", "dom_system")]
# The boot splash, big: waking, lit, sparkling.
SPLASH = ["wake", "happy", "sparkle"]
# The crop comes from these alone: a scene's props have to fit inside the
# keeper's own box, not widen it and shrink the keeper on every other frame.
CORE = ["calm", "blink", "happy", "curious", "wary", "alarm", "sleepy"]

BAYER4 = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def header_int(name):
    src = open(HALO_H).read()
    m = re.search(r"#define\s+%s\s+(\d+)" % name, src)
    if not m:
        sys.exit("to_lvgl: %s not found in pharos_halo.h" % name)
    return int(m.group(1))


def union_box(images):
    x0 = y0 = 10 ** 9
    x1 = y1 = 0
    for im in images:
        b = im.getchannel("A").point(lambda a: 255 if a > 4 else 0).getbbox()
        x0, y0 = min(x0, b[0]), min(y0, b[1])
        x1, y1 = max(x1, b[2]), max(y1, b[3])
    return x0, y0, x1, y1


def fit(im, box, w, h):
    """Crop to box, pad to the target aspect, downsample PREMULTIPLIED.

    Resampling straight RGBA averages the colour of fully transparent pixels
    (black, from Blender) into the edge, which draws a dark fringe round the
    keeper - invisible on black, a grey halo on anything else and a lie about
    the edge either way."""
    x0, y0, x1, y1 = box
    bw, bh = x1 - x0, y1 - y0
    # Pad the box out to w:h, centred, so nothing is squashed.
    if bw * h > bh * w:
        nh = bw * h / w
        y0 -= (nh - bh) / 2
        bh = nh
    else:
        nw = bh * w / h
        x0 -= (nw - bw) / 2
        bw = nw
    crop = im.crop((round(x0), round(y0), round(x0 + bw), round(y0 + bh)))
    pm = crop.convert("RGBa")
    small = pm.resize((w, h), Image.LANCZOS)
    return small.convert("RGBA")


def to_rgb565a8(im):
    w, h = im.size
    px = im.load()
    rgb = bytearray()
    alpha = bytearray()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            # Ordered dither before truncating to 5/6/5: the glass is one long
            # smooth gradient, and undithered RGB565 turns it into contour
            # lines you can count.
            d = (BAYER4[y & 3][x & 3] + 0.5) / 16.0
            r5 = min(31, int(r / 255.0 * 31 + d))
            g6 = min(63, int(g / 255.0 * 63 + d))
            b5 = min(31, int(b / 255.0 * 31 + d))
            v = (r5 << 11) | (g6 << 5) | b5
            if a == 0:
                v = 0
            rgb += bytes((v & 0xFF, v >> 8))  # little-endian, LVGL native
            alpha.append(a)
    return bytes(rgb) + bytes(alpha)


def c_array(name, data):
    lines = []
    for i in range(0, len(data), 16):
        lines.append("    " + ", ".join("0x%02x" % b for b in data[i:i + 16]) + ",")
    return ("static const uint8_t %s[%d] __attribute__((aligned(4))) = {\n%s\n};\n"
            % (name, len(data), "\n".join(lines)))


def emit(out, name, im, w, h):
    data = to_rgb565a8(im)
    name = STYLE + "_" + name
    out.append(c_array("k_%s_px" % name, data))
    out.append(
        "static const lv_image_dsc_t k_%s = {\n"
        "    .header = {\n"
        "        .magic = LV_IMAGE_HEADER_MAGIC,\n"
        "        .cf = LV_COLOR_FORMAT_RGB565A8,\n"
        "        .w = %d,\n"
        "        .h = %d,\n"
        "        .stride = %d,\n"
        "    },\n"
        "    .data_size = sizeof(k_%s_px),\n"
        "    .data = k_%s_px,\n"
        "};\n\n" % (name, w, h, w * 2, name, name))
    return len(data)


def main():
    h = header_int("PH_KEEPER_H")
    w = header_int("PH_KEEPER_W")
    bh = header_int("PH_KEEPER_BIG_H")
    bw = header_int("PH_KEEPER_BIG_W")
    images = {}
    for m in sorted(set(MOODS) | {f for _, f in FAMILY} | set(SPLASH)):
        p = os.path.join(RENDER, m + ".png")
        if not os.path.exists(p):
            sys.exit("to_lvgl: missing %s - run build_avatar.py first" % p)
        images[m] = Image.open(p).convert("RGBA")
    box = union_box([images[m] for m in CORE])
    # A little air so the halo round the lamp is not cut flat. Relative to
    # the render, so it means the same at any resolution.
    pad = max(4, images["calm"].size[0] // 80)
    box = (box[0] - pad, box[1] - pad, box[2] + pad, box[3] + pad)

    out = [
        "/* GENERATED by tools/avatar/to_lvgl.py from assets/avatar/render/.\n"
        " * Do not edit: change tools/avatar/build_avatar.py and regenerate.\n"
        " *\n"
        " * The keeper: every mood at %dx%d for THE ROOM, and the hello at\n"
        " * %dx%d for the boot splash. RGB565A8 and const, so it lives in flash\n"
        " * and costs no internal RAM. */\n" % (w, h, bw, bh),
        "#include \"lvgl.h\"\n#include \"pharos_halo.h\"\n#include \"pharos_keeper.h\"\n\n",
    ]
    sheet = Image.new("RGB", (len(MOODS) * (w * 2 + 16) + bw + 32, max(h * 2, bh) + 24),
                      (0, 0, 0))
    total = 0
    for i, m in enumerate(MOODS):
        small = fit(images[m], box, w, h)
        total += emit(out, m, small, w, h)
        bg = Image.new("RGBA", small.size, (0, 0, 0, 255))
        bg.alpha_composite(small)
        sheet.paste(bg.convert("RGB").resize((w * 2, h * 2), Image.NEAREST),
                    (12 + i * (w * 2 + 16), 12))
    # The families: only those not already emitted as a mood get pixels.
    fams = [f for _, f in FAMILY if f not in MOODS]
    for j, f in enumerate(fams):
        small = fit(images[f], box, w, h)
        total += emit(out, f, small, w, h)
    # The splash, big. Its own crop of the same union box, so it is the
    # same keeper at another size, not a re-framed one.
    x = len(MOODS) * (w * 2 + 16) + 16
    for j, f in enumerate(SPLASH):
        big = fit(images[f], box, bw, bh)
        total += emit(out, "big_" + f, big, bw, bh)
        if f == "happy":
            bg = Image.new("RGBA", big.size, (0, 0, 0, 255))
            bg.alpha_composite(big)
            sheet.paste(bg.convert("RGB"), (x, 12))

    out.append("const lv_image_dsc_t *pharos_keeper_image_%s(ph_mood_t m)\n{\n"
               "    static const lv_image_dsc_t *const k_table[PH_MOOD_N] = {\n" % STYLE)
    for m in MOODS:
        out.append("        [PH_MOOD_%s] = &k_%s_%s,\n" % (m.upper(), STYLE, m))
    out.append("    };\n    return ((unsigned)m < PH_MOOD_N && k_table[m]) ? k_table[m]"
               " : k_table[PH_MOOD_CALM];\n}\n\n")
    out.append("const lv_image_dsc_t *pharos_keeper_family_%s(ph_domain_t d)\n{\n"
               "    static const lv_image_dsc_t *const k_table[PH_DOM_N] = {\n" % STYLE)
    for dom, f in FAMILY:
        out.append("        [PH_DOM_%s] = &k_%s_%s,\n" % (dom, STYLE, f))
    out.append("    };\n    return ((unsigned)d < PH_DOM_N) ? k_table[d] : k_table[PH_DOM_SYSTEM];\n}\n\n")
    out.append("const lv_image_dsc_t *pharos_keeper_splash_%s(unsigned step)\n{\n"
               "    static const lv_image_dsc_t *const k_table[%d] = {\n" % (STYLE, len(SPLASH)))
    for f in SPLASH:
        out.append("        &k_%s_big_%s,\n" % (STYLE, f))
    out.append("    };\n    return k_table[(step < %du) ? step : %du];\n}\n" %
               (len(SPLASH), len(SPLASH) - 1))
    open(OUT_C, "w").write("".join(out))
    sheet.save(SHEET)
    print("to_lvgl: %d moods at %dx%d + splash %dx%d, %d bytes of flash -> %s" %
          (len(MOODS), w, h, bw, bh, total, os.path.relpath(OUT_C, ROOT)))

if __name__ == "__main__":
    main()
