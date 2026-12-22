#!/usr/bin/env python3
"""The README films: the keeper's day, sequenced by the firmware itself.

    python3 tools/avatar/make_gif.py [v1|v2]

Compiles tools/avatar/frames.c against the firmware's own ph_mood_frame() and
asks it which frame the device shows, through a script of moods. The pictures
are the renders the firmware's images are made from, and a frame that leans
differently from the last one glides there about the foot, as it does on the
glass (lean_cb in pharos_hud.c). So the film shows the keeper doing what the
device does, at the same times, and nothing else.

An animated WebP and not a GIF, whatever the name says: a GIF has 256 colours
for a glossy globe, which came out in bands, and was cut to ten frames a
second to keep its size down.

Writes assets/branding/keeper_alive.webp, or lantern_alive.webp for v1.
"""
import math
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import to_lvgl  # noqa: E402 - for how each frame stands

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
STYLE = sys.argv[1] if len(sys.argv) > 1 else "v2"
RENDER = os.path.join(ROOT, "assets", "avatar",
                      "render" if STYLE == "v1" else "render_v2")
OUT = os.path.join(ROOT, "assets", "branding",
                   "lantern_alive.webp" if STYLE == "v1" else "keeper_alive.webp")

STEP = 40   # ms per film frame: twenty-five a second
LEAN, LEAN_FAST = 220, 130  # PH_KEEPER_LEAN_MS, and in an alarm
# (mood, firmware time to start at, how long, caption). The calm windows are
# chosen where the firmware's own cycle puts each idle scene.
SCRIPT = [
    ("calm",    0,      4400, "all quiet"),
    ("calm",    12900,  2800, "all quiet - listening"),
    ("calm",    42000,  2800, "all quiet - a cup of tea"),
    ("calm",    75600, 2600, "all quiet - sweeping the beam"),
    ("calm",    109200, 2600, "all quiet - reading"),
    ("calm",    142800, 2200, "all quiet - radar"),
    ("calm",    176400, 2100, "all quiet - dancing"),
    ("calm",    193200, 2400, "all quiet - juggling"),
    ("curious", 0,      12000, "worth a look"),
    ("wary",    0,      6450, "a real finding"),
    ("alarm",   0,      3000, "act on this"),
    ("cheer_a", 0,      3000, "all clear"),
    ("sleepy",  0,      14400, "not watching"),
]

W, H, KH = 320, 360, 290


def build_frames_tool(tmp):
    exe = os.path.join(tmp, "frames")
    inc = ["components/pharos_core/include", "components/pharos_engine/include",
           "components/pharos_radio/include", "components/pharos_ui/include"]
    src = ["tools/avatar/frames.c", "components/pharos_ui/pharos_halo.c",
           "components/pharos_ui/pharos_style.c", "components/pharos_ui/pharos_round.c",
           "components/pharos_ui/pharos_dial.c", "components/pharos_core/pharos_conf.c",
           "components/pharos_engine/pharos_catalogue.c"]
    cmd = ["cc", "-std=c11", "-O1"] + ["-I" + os.path.join(ROOT, i) for i in inc] \
        + [os.path.join(ROOT, s) for s in src] + ["-lm", "-o", exe]
    subprocess.run(cmd, check=True)
    return exe


def keeper(name, cache):
    if name not in cache:
        im = Image.open(os.path.join(RENDER, name + ".png")).convert("RGBA")
        cache[name] = im
    return cache[name]


def main():
    cache = {}
    with tempfile.TemporaryDirectory() as tmp:
        exe = build_frames_tool(tmp)
        seq = []
        for mood, t0, dur, cap in SCRIPT:
            out = subprocess.run([exe, mood, str(t0), str(dur), str(STEP)],
                                 check=True, capture_output=True, text=True).stdout
            seq += [(n, cap) for n in out.split()]

    # One shared crop for every frame, so the keeper never jumps.
    box = None
    for n, _ in seq:
        b = keeper(n, cache).getchannel("A").point(lambda a: 255 if a > 6 else 0).getbbox()
        box = b if box is None else (min(box[0], b[0]), min(box[1], b[1]),
                                     max(box[2], b[2]), max(box[3], b[3]))
    bw, bh = box[2] - box[0], box[3] - box[1]
    scale = KH / bh
    font = ImageFont.truetype("/System/Library/Fonts/Avenir Next.ttc", 20, index=5)

    stand = to_lvgl.stances()
    calm = keeper("calm", cache).getchannel("A").point(lambda a: 255 if a > 4 else 0).getbbox()
    fx, fy = (calm[0] + calm[2]) / 2, calm[3]

    def posed(name, lean, wide, tall):
        """The render, turned and stretched about the foot."""
        im = keeper(name, cache)
        if abs(lean) < 0.05 and abs(wide - 1) < 0.002 and abs(tall - 1) < 0.002:
            return im
        a = math.radians(lean)
        c, n = math.cos(a), math.sin(a)
        # Where each drawn pixel comes from: turn back, then unstretch.
        m = (c / wide, n / wide, fx - (c * fx + n * fy) / wide,
             -n / tall, c / tall, fy - (-n * fx + c * fy) / tall)
        pm = im.convert("RGBa").transform(im.size, Image.AFFINE, m, Image.BICUBIC)
        return pm.convert("RGBA")

    frames, durations = [], []
    last = None
    prev, since, start, now = None, LEAN, (0.0, 1.0, 1.0), (0.0, 1.0, 1.0)
    for n, cap in seq:
        since += STEP
        if n != prev:
            if prev is not None:
                a, b = stand[prev], stand[n]
                start = (a[0] + now[0] - b[0], a[1] * now[1] / b[1], a[2] * now[2] / b[2])
                since = 0
            prev = n
        t = min(1.0, since / (LEAN_FAST if n.startswith("alarm") else LEAN))
        k = (1 - t) ** 2            # let go fast, settle slowly
        now = (start[0] * k, 1 + (start[1] - 1) * k, 1 + (start[2] - 1) * k)
        key = (n, cap, tuple(round(v, 3) for v in now))
        if key == last:
            durations[-1] += STEP
            continue
        last = key
        im = posed(n, *now).crop(box)
        im = im.resize((round(bw * scale), KH), Image.LANCZOS)
        canvas = Image.new("RGBA", (W, H), (0, 0, 0, 255))
        canvas.alpha_composite(im, ((W - im.width) // 2, 8))
        d = ImageDraw.Draw(canvas)
        tw = d.textlength(cap, font=font)
        d.text(((W - tw) / 2, H - 46), cap, font=font, fill=(207, 200, 188))
        frames.append(canvas.convert("RGB"))
        durations.append(STEP)
    frames[0].save(OUT, save_all=True, append_images=frames[1:], duration=durations,
                   loop=0, quality=82, method=4)
    print("make_gif: %d frames, %.1f s, %d KB -> %s" % (
        len(frames), sum(durations) / 1000, os.path.getsize(OUT) // 1024,
        os.path.relpath(OUT, ROOT)))


if __name__ == "__main__":
    main()
