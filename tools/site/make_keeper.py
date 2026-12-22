#!/usr/bin/env python3
"""The keeper on the website, sequenced by the firmware itself.

    python3 tools/site/make_keeper.py            write the two files
    python3 tools/site/make_keeper.py --check    are they still the firmware's?

Compiles tools/avatar/frames.c against the firmware's own ph_mood_frame() and
asks it which frame the device shows, moment by moment, in each of the five moods.
The pictures are the renders the firmware's images are made from. So the page
shows the keeper doing what the device does, at the device's own times, and
cannot show it doing anything else. Same idea as tools/avatar/make_gif.py; the
difference is the output: a GIF plays one fixed film, and the page wants to
let the reader pick a mood and read what it means.

Writes, into docs/flasher/:

    keeper.webp   every frame that is used, once, in a grid
    keeper.json   where each frame sits in the grid, and for each mood the
                  frames in order with how long each is held

Needs Pillow with WebP, and a C compiler. Run it again when the keeper's
renders or its animation code change; the two files are committed.

--check needs only the C compiler. It asks the firmware again and compares
with the committed keeper.json, so the page's claim that the timing is the
firmware's own cannot go stale without CI saying so.
"""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
RENDER = os.path.join(ROOT, "assets", "avatar", "render_v2")
OUT_DIR = os.path.join(ROOT, "docs", "flasher")

STEP = 10    # ms per sampled frame; every hold is a multiple of it
CELL_H = 400  # px; the page shows the keeper about 240 px tall, so under 2x
COLS = 8

# The device's own verdict colours (pharos_style.h, PS_GOOD .. PS_BAD), and
# the words the keeper stands over. The windows of firmware time for the
# quiet room are the ones make_gif.py uses: where the firmware's own cycle
# puts each idle scene.
MOODS = [
    {
        "mood": "calm", "word": "all quiet", "lamp": "#39DB84",
        "means": "Nothing heard that asks anything of you. The keeper gets "
                 "on with its day.",
        "windows": [(0, 4400, ""), (12900, 2800, "listening"),
                    (42000, 2800, "a cup of tea"),
                    (75600, 2600, "sweeping the beam"),
                    (109200, 2600, "reading"), (142800, 2200, "radar"),
                    (176400, 2800, "a dance"), (193200, 2800, "juggling"),
                    (210000, 4200, "a shooting star")],
    },
    {
        "mood": "curious", "word": "worth a look", "lamp": "#FFC34A",
        "means": "Something out of the ordinary, and not yet evidence of "
                 "anything.",
        "windows": [(0, 12000, "")],
    },
    {
        "mood": "wary", "word": "a real finding", "lamp": "#EF9239",
        "means": "Evidence that holds up. Read what it found before you "
                 "carry on.",
        "windows": [(0, 6450, "")],
    },
    {
        "mood": "alarm", "word": "act on this", "lamp": "#E75142",
        "means": "Something is being done to the air around you. The page "
                 "under it says what to do.",
        "windows": [(0, 3000, "")],
    },
    {
        "mood": "sleepy", "word": "not watching", "lamp": "#8A8478",
        "means": "Nothing is listening, so quiet here would mean nothing. "
                 "It says so instead.",
        "windows": [(0, 14400, "")],
    },
]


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


def main():
    check = "--check" in sys.argv[1:]

    # 1. Ask the firmware what it shows.
    with tempfile.TemporaryDirectory() as tmp:
        exe = build_frames_tool(tmp)
        for m in MOODS:
            m["raw"] = []
            for t0, dur, scene in m["windows"]:
                out = subprocess.run(
                    [exe, m["mood"], str(t0), str(dur), str(STEP)],
                    check=True, capture_output=True, text=True).stdout
                m["raw"] += [(n, scene) for n in out.split()]

    # 2. Every frame that is used, once, in the order it first appears.
    names = []
    for m in MOODS:
        for n, _ in m["raw"]:
            if n not in names:
                names.append(n)

    # 3. Each mood as runs: [frame, milliseconds, scene].
    scenes = [""]
    moods = []
    for m in MOODS:
        runs = []
        for n, scene in m["raw"]:
            if scene not in scenes:
                scenes.append(scene)
            key = [names.index(n), scenes.index(scene)]
            if runs and runs[-1][0] == key[0] and runs[-1][2] == key[1]:
                runs[-1][1] += STEP
            else:
                runs.append([key[0], STEP, key[1]])
        moods.append({"mood": m["mood"], "word": m["word"], "lamp": m["lamp"],
                      "means": m["means"], "runs": runs})

    if check:
        with open(os.path.join(OUT_DIR, "keeper.json")) as f:
            have = json.load(f)
        want = {"frames": names, "scenes": scenes, "moods": moods}
        stale = [k for k in want if have.get(k) != want[k]]
        if stale:
            print("make_keeper: docs/flasher/keeper.json is not what the "
                  "firmware shows now (%s differ). Run tools/site/"
                  "make_keeper.py and commit both files." % ", ".join(stale))
            return 1
        print("make_keeper: keeper.json matches the firmware, %d frames, "
              "%d moods" % (len(names), len(moods)))
        return 0

    # 4. The pictures, in one grid.
    from PIL import Image
    renders = {n: Image.open(os.path.join(RENDER, n + ".png")).convert("RGBA")
               for n in names}

    # One shared crop for every frame, so the keeper never jumps.
    box = None
    for im in renders.values():
        b = im.getchannel("A").point(lambda a: 255 if a > 6 else 0).getbbox()
        box = b if box is None else (min(box[0], b[0]), min(box[1], b[1]),
                                     max(box[2], b[2]), max(box[3], b[3]))
    bw, bh = box[2] - box[0], box[3] - box[1]
    cell_w = round(bw * CELL_H / bh)
    rows = -(-len(names) // COLS)
    sheet = Image.new("RGBA", (COLS * cell_w, rows * CELL_H), (0, 0, 0, 0))
    for i, n in enumerate(names):
        im = renders[n].crop(box).resize((cell_w, CELL_H), Image.LANCZOS)
        sheet.paste(im, ((i % COLS) * cell_w, (i // COLS) * CELL_H))
    webp = os.path.join(OUT_DIR, "keeper.webp")
    sheet.save(webp, "WEBP", quality=80, method=6)

    doc = {"cell": [cell_w, CELL_H], "cols": COLS, "rows": rows,
           "frames": names, "scenes": scenes, "moods": moods}
    with open(os.path.join(OUT_DIR, "keeper.json"), "w") as f:
        json.dump(doc, f, separators=(",", ":"))
        f.write("\n")

    print("make_keeper: %d frames in a %dx%d grid of %dx%d cells, %d KB" % (
        len(names), COLS, rows, cell_w, CELL_H, os.path.getsize(webp) // 1024))
    for m in moods:
        print("  %-8s %-15s %4.1f s in %d runs" % (
            m["mood"], m["word"], sum(r[1] for r in m["runs"]) / 1000,
            len(m["runs"])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
