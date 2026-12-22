#!/usr/bin/env python3
"""The README animation: the keeper's day, sequenced by the firmware itself.

    python3 tools/avatar/make_gif.py [v1|v2]

Compiles tools/avatar/frames.c against the firmware's own ph_mood_frame() and
asks it which frame the device shows every 100 ms, through a script of moods.
The pictures are the renders the firmware's images are made from. So the GIF
shows the keeper doing exactly what the device does - the blinks, glances and
idle scenes come from the same code, at the same times - and nothing else.

Writes assets/branding/keeper_alive.gif, or lantern_alive.gif for v1.
"""
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
STYLE = sys.argv[1] if len(sys.argv) > 1 else "v2"
RENDER = os.path.join(ROOT, "assets", "avatar",
                      "render" if STYLE == "v1" else "render_v2")
OUT = os.path.join(ROOT, "assets", "branding",
                   "lantern_alive.gif" if STYLE == "v1" else "keeper_alive.gif")

STEP = 100  # ms per sampled frame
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
    ("calm",    193200, 2000, "all quiet - juggling"),
    ("curious", 0,      8000, "worth a look"),
    ("wary",    0,      4300, "a real finding"),
    ("alarm",   0,      3000, "act on this"),
    ("cheer_a", 0,      2400, "all clear"),
    ("sleepy",  0,      7200, "not watching"),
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

    frames, durations = [], []
    last = None
    for n, cap in seq:
        key = (n, cap)
        if key == last:
            durations[-1] += STEP
            continue
        last = key
        im = keeper(n, cache).crop(box)
        im = im.resize((round(bw * scale), KH), Image.LANCZOS)
        canvas = Image.new("RGBA", (W, H), (0, 0, 0, 255))
        canvas.alpha_composite(im, ((W - im.width) // 2, 8))
        d = ImageDraw.Draw(canvas)
        tw = d.textlength(cap, font=font)
        d.text(((W - tw) / 2, H - 46), cap, font=font, fill=(207, 200, 188))
        frames.append(canvas.convert("RGB").quantize(colors=128, method=Image.MEDIANCUT))
        durations.append(STEP)
    frames[0].save(OUT, save_all=True, append_images=frames[1:], duration=durations,
                   loop=0, optimize=True, disposal=1)
    print("make_gif: %d frames, %.1f s, %d KB -> %s" % (
        len(frames), sum(durations) / 1000, os.path.getsize(OUT) // 1024,
        os.path.relpath(OUT, ROOT)))


if __name__ == "__main__":
    main()
