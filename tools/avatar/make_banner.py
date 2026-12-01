#!/usr/bin/env python3
"""The README banner and social card: the keeper, on true black, in gold.

    python3 tools/avatar/make_banner.py

writes assets/branding/banner.png (1280x640 - GitHub's social-card size) and
assets/branding/keeper_moods.png (the mood strip for the README).

Built from the same renders the firmware uses (assets/avatar/render/), so the
banner can never show a keeper the device does not. 1280x640 with an 80 px
safe border: GitHub crops social cards at different ratios on different
surfaces, and anything inside the border survives all of them.
"""
import os

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
RENDER = os.path.join(ROOT, "assets", "avatar", "render_v2")  # the lighthouse
OUT = os.path.join(ROOT, "assets", "branding")

W, H, SAFE = 1280, 640, 80
INK = (0, 0, 0)
PAPER = (243, 241, 236)        # warm white
BODY = (207, 200, 188)
DIM = (140, 133, 122)
BRASS = (201, 151, 63)         # deep gold: small text
SHINE = (232, 194, 106)        # bright gold: marks only

FONTS = "/System/Library/Fonts/Supplemental/"
SYS = "/System/Library/Fonts/"


def font(path, size, index=0):
    try:
        return ImageFont.truetype(path, size, index=index)
    except OSError:
        return ImageFont.load_default()


def keeper(name, height):
    im = Image.open(os.path.join(RENDER, name + ".png")).convert("RGBA")
    im = im.crop(im.getchannel("A").point(lambda a: 255 if a > 6 else 0).getbbox())
    w = round(im.width * height / im.height)
    return im.resize((w, height), Image.LANCZOS)


def spaced(draw, xy, text, f, fill, track):
    x, y = xy
    for ch in text:
        draw.text((x, y), ch, font=f, fill=fill)
        x += draw.textlength(ch, font=f) + track
    return x


def banner_frame(keeper_name):
    img = Image.new("RGB", (W, H), INK)

    # A soft lamp-glow behind the keeper: the one place colour pools.
    glow = Image.new("L", (W, H), 0)
    ImageDraw.Draw(glow).ellipse((700, 70, 1180, 550), fill=70)
    glow = glow.filter(ImageFilter.GaussianBlur(90))
    img.paste(Image.new("RGB", (W, H), (120, 88, 30)), (0, 0), glow)

    # A hairline ring - the round glass the keeper lives on.
    d = ImageDraw.Draw(img)
    d.ellipse((728, 98, 1152, 522), outline=(60, 47, 22), width=2)

    k = keeper(keeper_name, 420)
    img.paste(k, (940 - k.width // 2, 320 - k.height // 2 + 6), k)

    title = font(FONTS + "Baskerville.ttc", 132, index=1)
    kicker = font(FONTS + "../Avenir Next.ttc", 21, index=5)
    body = font(SYS + "Avenir Next.ttc", 27, index=7)
    small = font(SYS + "Avenir Next.ttc", 19, index=5)

    x = SAFE
    d.text((x - 4, 120), "Pharos", font=title, fill=PAPER)
    d.line((x, 282, x + 92, 282), fill=SHINE, width=3)
    spaced(d, (x, 304), "THE LIGHTHOUSE THAT LISTENS", kicker, BRASS, 4)

    lines = [
        "Receive-only Wi-Fi and Bluetooth defence.",
        "Tells you what is happening, in plain words -",
        "and shows its working when you ask.",
    ]
    y = 368
    for ln in lines:
        d.text((x, y), ln, font=body, fill=BODY)
        y += 40

    d.text((x, H - SAFE - 22), "ESP32-S3  ·  1.75\" round AMOLED  ·  MIT",
           font=small, fill=DIM)

    return img


def banner():
    os.makedirs(OUT, exist_ok=True)
    banner_frame("happy").save(os.path.join(OUT, "banner.png"), optimize=True)


def banner_alive():
    """The README's banner with the keeper alive in it: it blinks, glances
    about, sweeps the beam, and sparkles - the same frames the device shows,
    on the same black. The still banner stays the social card."""
    script = [("calm", 1800), ("blink", 120), ("calm", 1400), ("look_l", 700),
              ("calm", 600), ("look_r", 700), ("calm", 900), ("blink", 120),
              ("calm", 700), ("beam_l", 500), ("beam_r", 500), ("beam_l", 500),
              ("calm", 1200), ("happy", 900), ("sparkle", 700), ("happy", 600),
              ("calm", 1500), ("blink", 120)]
    frames, durations = [], []
    cache = {}
    for name, ms in script:
        if name not in cache:
            cache[name] = banner_frame(name).quantize(colors=128, method=Image.MEDIANCUT)
        frames.append(cache[name])
        durations.append(ms)
    frames[0].save(os.path.join(OUT, "banner_alive.gif"), save_all=True,
                   append_images=frames[1:], duration=durations, loop=0,
                   optimize=True, disposal=1)


def moods():
    names = [("calm", "all quiet"), ("curious", "worth a look"),
             ("wary", "a real finding"), ("alarm", "act on this"),
             ("sleepy", "not watching")]
    cell, h = 220, 300
    img = Image.new("RGB", (cell * len(names), h), INK)
    d = ImageDraw.Draw(img)
    f = font(SYS + "Avenir Next.ttc", 22, index=5)
    for i, (n, label) in enumerate(names):
        k = keeper(n, 210)
        img.paste(k, (i * cell + (cell - k.width) // 2, 18), k)
        tw = d.textlength(label, font=f)
        d.text((i * cell + (cell - tw) / 2, 248), label, font=f, fill=BODY)
    img.save(os.path.join(OUT, "keeper_moods.png"), optimize=True)


def scenes():
    names = [("listen_a", "listening"), ("tea_a", "tea"), ("read_a", "reading"),
             ("beam_l", "sweeping"), ("radar_b", "radar"), ("cheer_a", "all clear")]
    cell, h = 200, 280
    img = Image.new("RGB", (cell * len(names), h), INK)
    d = ImageDraw.Draw(img)
    f = font(SYS + "Avenir Next.ttc", 21, index=5)
    for i, (n, label) in enumerate(names):
        k = keeper(n, 196)
        img.paste(k, (i * cell + (cell - k.width) // 2, 18), k)
        tw = d.textlength(label, font=f)
        d.text((i * cell + (cell - tw) / 2, 236), label, font=f, fill=BODY)
    img.save(os.path.join(OUT, "keeper_scenes.png"), optimize=True)


if __name__ == "__main__":
    banner()
    banner_alive()
    moods()
    scenes()
    print("make_banner: banner.png, banner_alive.gif, keeper_moods.png, keeper_scenes.png")
