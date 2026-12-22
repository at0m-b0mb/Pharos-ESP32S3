#!/usr/bin/env python3
"""Turn the keeper renders into LVGL images the firmware links in.

    python3 tools/avatar/to_lvgl.py

reads   assets/avatar/render/<mood>.png      (RGBA, from build_avatar.py)
writes  components/pharos_ui/img/pharos_keeper_img_<style>.c  (deflated RGB565A8, const, in flash):
        every mood at PH_KEEPER_W x _H, the hello again at PH_KEEPER_BIG_*
        assets/avatar/keeper_sheet.png       (every mood at device size, on black)

WHY RGB565A8. The panel is 16-bit, so RGB565 is what the pixels become
anyway, and the separate A8 plane keeps the soft edge against true black
that makes the keeper look like an object rather than a sticker.

WHY DEFLATED. A frame is 53 KB and there were 38 of them for each of two
keepers: 4.4 MB of a 7 MB app partition, which left room for about ten more
pictures in the whole product. A render like this is mostly flat colour and
empty corners, and raw deflate takes it to a quarter (measured: 2,184,000
bytes to 493,026 for the lighthouse). The ESP32-S3 has an inflater in its
mask ROM, so unpacking costs no flash at all, and since v4.5.0 there are
5.7 MB of PSRAM doing nothing. pharos_keeper.c inflates the frame an image
object is about to show into that object's own buffer; nothing here is ever
drawn straight from flash any more.

ONE CROP FOR EVERY MOOD. The box is the union of every render's bounding box,
so switching mood never moves the keeper. Cropping each mood to its own box
made the sleepy one - which leans - jump sideways when it woke up.

The sprite height is fixed by the home face's geometry, not by taste: see
PH_KEEPER_H in pharos_halo.h, which this script reads so the two cannot drift.
"""
import os
import ast
import re
import sys
import zlib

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
         "look_up",
         # The in-betweens (build_avatar.py, "in-betweens"): what lies
         # between two poses, so a run of frames is motion.
         "hello_1", "hello_2", "wave_a", "wave_c", "sparkle_b", "blink_half",
         "tea_lo", "tea_mid", "tea_ahh", "beam_fl", "beam_f", "beam_fr",
         "radar_0", "radar_c", "read_l", "read_r", "read_turn",
         "listen_l", "listen_r", "cheer_dn", "alarm_in", "alarm_mid",
         "wary_c", "sleepy_z3", "yawn",
         # More of the quiet room (build_avatar.py, "more scenes").
         "ship_1", "ship_2", "ship_3", "ship_4", "ship_5", "ship_6", "ship_7",
         "ship_8", "moth_1", "moth_2", "moth_3", "moth_4", "moth_5", "moth_6",
         "bub_1", "bub_2", "bub_3", "bub_4", "bub_5", "bub_6",
         "sneeze_1", "sneeze_2", "sneeze_3",
         "beam_l2", "beam_fl2", "beam_fr2", "beam_r2",
         "flag_a", "flag_b", "flag_c", "flag_d",
         # Life in every mood (build_avatar.py, "worth a look" and "more life").
         "cur_l", "cur_r", "cur_blink", "cur_q1", "cur_q3",
         "search_1", "search_2", "search_3", "search_4", "wary_up",
         "wary_sh1", "wary_sh2", "wary_blink", "alarm_l", "alarm_r",
         "alarm_ex", "alarm_ex2", "sleepy_out", "sleepy_nod", "snore_1",
         "snore_2", "snore_3", "cheer_l", "cheer_r", "dance_1",
         "dance_2", "dance_3", "dance_4", "juggle_1", "juggle_2",
         "juggle_3", "juggle_4", "star_1", "star_2", "star_3",
         "star_4",
         "juggle_1b", "juggle_2b", "juggle_3b", "juggle_4b", "star_1b",
         "star_2b", "star_3b", "search_2b", "snore_1b", "snore_2b",
         "juggle_1a", "juggle_1c", "juggle_2a", "juggle_2c",
         "juggle_3a", "juggle_3c", "juggle_4a", "juggle_4c"]
# THE LANTERN HAS NO ARMS, so it has no signal flags. For those frames it
# shows ones it already has - it looks about, and smiles - which costs no
# flash, and is why its table has an entry for every mood all the same.
STANDS_IN = {"flag_a": "calm", "flag_b": "look_r", "flag_c": "look_l",
             "flag_d": "happy"} if STYLE == "v1" else {}
# The drawer's card pictures, one per detector family, in ph_domain_t order.
# Bluetooth is the headphones the keeper already listens on.
FAMILY = [("WIFI", "dom_wifi"), ("BLE", "listen_b"), ("RF", "dom_rf"),
          ("AUDIO", "dom_audio"), ("NET", "dom_net"), ("AIR", "dom_air"),
          ("TRAIN", "dom_train"), ("SYSTEM", "dom_system")]
# The boot splash, big, in ph_splash_t order (pharos_halo.h): asleep, the
# lamp catching, awake, the arm coming up, and the wave with its sparkles.
SPLASH = ["wake", "wake_1", "wake_2", "hello_1", "hello_2", "wave_a",
          "happy", "wave_c", "sparkle_b", "sparkle"]
# The crop comes from these alone: a scene's props have to fit inside the
# keeper's own box, not widen it and shrink the keeper on every other frame.
CORE = ["calm", "blink", "happy", "curious", "wary", "alarm", "sleepy"]

def stances():
    """How each frame stands: (lean in degrees, across, up), read out of the
    tables build_avatar.py draws from. Read, not imported: that file needs
    Blender's Python."""
    lean, form = {}, {}
    for node in ast.walk(ast.parse(open(os.path.join(HERE, "build_avatar.py")).read())):
        if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name):
            name, d = node.targets[0].id, node.value
        elif isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) \
                and node.func.attr == "update" and isinstance(node.func.value, ast.Name) and node.args:
            name, d = node.func.value.id, node.args[0]
        else:
            continue
        if name not in ("MOODS", "XFORM") or not isinstance(d, ast.Dict):
            continue
        for k, v in zip(d.keys, d.values):
            if name == "MOODS":
                lean[k.value] = float(ast.literal_eval(v.elts[6]))
            else:
                form[k.value] = ast.literal_eval(v)
    return {m: (lean[m],) + tuple(form.get(m, (1.0, 1.0))) for m in lean}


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


def deflate(data):
    """Raw deflate (no zlib header, no checksum): what the ROM's
    tinfl_decompress() reads when it is not asked to parse a header."""
    co = zlib.compressobj(9, zlib.DEFLATED, -15)
    return co.compress(data) + co.flush()


def emit(out, name, im, w, h, foot, stand):
    data = to_rgb565a8(im)
    z = deflate(data)
    assert zlib.decompress(z, -15) == data
    name = STYLE + "_" + name
    out.append(c_array("k_%s_z" % name, z))
    out.append(
        "static const ph_keeper_pack_t k_%s = {\n"
        "    .z = k_%s_z,\n"
        "    .zlen = sizeof(k_%s_z),\n"
        "    .w = %d,\n"
        "    .h = %d,\n"
        "    .foot_x = %d,\n"
        "    .foot_y = %d,\n"
        "    .lean = %d,\n"
        "    .wide = %d,\n"
        "    .tall = %d,\n"
        "};\n\n" % (name, name, name, w, h, foot[0], foot[1], round(stand[0] * 10),
                          round(stand[1] * 1000), round(stand[2] * 1000)))
    return len(z)


def main():
    h = header_int("PH_KEEPER_H")
    w = header_int("PH_KEEPER_W")
    bh = header_int("PH_KEEPER_BIG_H")
    bw = header_int("PH_KEEPER_BIG_W")
    images = {}
    for m in sorted((set(MOODS) - set(STANDS_IN)) | {f for _, f in FAMILY} | set(SPLASH)):
        p = os.path.join(RENDER, m + ".png")
        if not os.path.exists(p):
            sys.exit("to_lvgl: missing %s - run build_avatar.py first" % p)
        images[m] = Image.open(p).convert("RGBA")
    box = union_box([images[m] for m in CORE])
    # A little air so the halo round the lamp is not cut flat. Relative to
    # the render, so it means the same at any resolution.
    pad = max(4, images["calm"].size[0] // 80)
    box = (box[0] - pad, box[1] - pad, box[2] + pad, box[3] + pad)

    # The foot, which every lean turns about: the middle of the calm keeper's
    # base, carried through the crop the way fit() does it.
    stand = stances()
    cb = images["calm"].getchannel("A").point(lambda a: 255 if a > 4 else 0).getbbox()

    def foot(fw, fh):
        k = min(fw / (box[2] - box[0]), fh / (box[3] - box[1]))
        return (round(fw / 2 + ((cb[0] + cb[2]) / 2 - (box[0] + box[2]) / 2) * k),
                round(fh / 2 + (cb[3] - (box[1] + box[3]) / 2) * k))

    out = [
        "/* GENERATED by tools/avatar/to_lvgl.py from assets/avatar/render/.\n"
        " * Do not edit: change tools/avatar/build_avatar.py and regenerate.\n"
        " *\n"
        " * The keeper: every mood at %dx%d for THE ROOM, and the hello at\n"
        " * %dx%d for the boot splash. Each is RGB565A8, raw-deflated; see\n"
        " * pharos_keeper.c for how one gets to the glass. */\n" % (w, h, bw, bh),
        "#include \"lvgl.h\"\n#include \"pharos_halo.h\"\n#include \"pharos_keeper.h\"\n\n",
    ]
    drawn = [m for m in MOODS if m not in STANDS_IN]
    sheet = Image.new("RGB", (len(drawn) * (w * 2 + 16) + bw + 32, max(h * 2, bh) + 24),
                      (0, 0, 0))
    total = 0
    for i, m in enumerate(drawn):
        small = fit(images[m], box, w, h)
        total += emit(out, m, small, w, h, foot(w, h), stand[m])
        bg = Image.new("RGBA", small.size, (0, 0, 0, 255))
        bg.alpha_composite(small)
        sheet.paste(bg.convert("RGB").resize((w * 2, h * 2), Image.NEAREST),
                    (12 + i * (w * 2 + 16), 12))
    # The families: only those not already emitted as a mood get pixels.
    fams = [f for _, f in FAMILY if f not in drawn]
    for j, f in enumerate(fams):
        small = fit(images[f], box, w, h)
        total += emit(out, f, small, w, h, foot(w, h), stand[f])
    # The splash, big. Its own crop of the same union box, so it is the
    # same keeper at another size, not a re-framed one.
    x = len(drawn) * (w * 2 + 16) + 16
    for j, f in enumerate(SPLASH):
        big = fit(images[f], box, bw, bh)
        total += emit(out, "big_" + f, big, bw, bh, foot(bw, bh), stand[f])
        if f == "happy":
            bg = Image.new("RGBA", big.size, (0, 0, 0, 255))
            bg.alpha_composite(big)
            sheet.paste(bg.convert("RGB"), (x, 12))

    out.append("const ph_keeper_pack_t *pharos_keeper_image_%s(ph_mood_t m)\n{\n"
               "    static const ph_keeper_pack_t *const k_table[PH_MOOD_N] = {\n" % STYLE)
    for m in MOODS:
        out.append("        [PH_MOOD_%s] = &k_%s_%s,\n"
                   % (m.upper(), STYLE, STANDS_IN.get(m, m)))
    out.append("    };\n    return ((unsigned)m < PH_MOOD_N && k_table[m]) ? k_table[m]"
               " : k_table[PH_MOOD_CALM];\n}\n\n")
    out.append("const ph_keeper_pack_t *pharos_keeper_family_%s(ph_domain_t d)\n{\n"
               "    static const ph_keeper_pack_t *const k_table[PH_DOM_N] = {\n" % STYLE)
    for dom, f in FAMILY:
        out.append("        [PH_DOM_%s] = &k_%s_%s,\n" % (dom, STYLE, f))
    out.append("    };\n    return ((unsigned)d < PH_DOM_N) ? k_table[d] : k_table[PH_DOM_SYSTEM];\n}\n\n")
    out.append("const ph_keeper_pack_t *pharos_keeper_splash_%s(ph_splash_t f)\n{\n"
               "    static const ph_keeper_pack_t *const k_table[PH_SPLASH_N] = {\n" % STYLE)
    for f in SPLASH:
        out.append("        [PH_SPLASH_%s] = &k_%s_big_%s,\n" % (f.upper(), STYLE, f))
    out.append("    };\n    return ((unsigned)f < PH_SPLASH_N && k_table[f]) ? k_table[f]"
               " : k_table[PH_SPLASH_HAPPY];\n}\n")
    open(OUT_C, "w").write("".join(out))
    sheet.save(SHEET)
    print("to_lvgl: %d moods at %dx%d + splash %dx%d, %d bytes of flash (deflated) -> %s" %
          (len(drawn), w, h, bw, bh, total, os.path.relpath(OUT_C, ROOT)))

if __name__ == "__main__":
    main()
