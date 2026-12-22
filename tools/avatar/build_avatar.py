"""Build and render the Pharos keeper - the little lighthouse on the glass.

Runs INSIDE Blender, headless:

    /Applications/Blender.app/Contents/MacOS/Blender -b -P tools/avatar/build_avatar.py

or via `make -C tools/avatar` (which also converts the renders for LVGL).

WHAT IT IS FOR. The keeper is not decoration. Every mood is the face of a
state the device already reports - the same 0..3 scale the ring dots and the
aura use - and the lamp on its head is lit in exactly that state's colour.
So the character can never say something the headline does not: a calm
keeper over ACT ON THIS would be a lie, and the mapping that prevents it lives
in pharos_halo.c (ph_mood_of), host-tested, not here.

Everything is built from primitives by this script, so the character is
reproducible from source and a change is a diff, not a binary. The .blend it
saves (assets/avatar/pharos_keeper.blend) is there to LOOK at and play with
in Blender; edits made there are lost the next time this runs - put them in
here.

Output: assets/avatar/render/<mood>.png, 768x768, transparent background.
"""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
# v1 is the lantern on a stub; v2 is a whole chibi lighthouse with arms.
# KEEPER_STYLE=v2 renders v2 to its own folder, so trying it never
# overwrites the keeper the firmware is built from.
STYLE = os.environ.get("KEEPER_STYLE", "v1")
_SUFFIX = "" if STYLE == "v1" else "_" + STYLE
# TRYING A FRAME. KEEPER_OUT renders somewhere else, KEEPER_SAMPLES and
# KEEPER_RES make it quick, and KEEPER_NO_BLEND=1 leaves the saved .blend
# alone - so a frame can be looked at before anything committed changes.
OUT_DIR = os.environ.get("KEEPER_OUT") or os.path.join(
    ROOT, "assets", "avatar", "render" + _SUFFIX)
BLEND = os.path.join(ROOT, "assets", "avatar", "pharos_keeper%s.blend" % _SUFFIX)

RES = int(os.environ.get("KEEPER_RES", "768"))
SAMPLES = int(os.environ.get("KEEPER_SAMPLES", "96"))

# ---------------------------------------------------------------- palette --
# Mirrors pharos_style.h. The lamp is lit in the STATE colour, never in the
# house gold: gold is what the keeper is made of, not what it is saying.
def hex_rgb(h):
    h = h.lstrip("#")
    srgb = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    # Blender colours are linear.
    return tuple(c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
                 for c in srgb)

PS_GOOD = "#39DB84"   # nothing to do here
PS_WARN = "#FFC34A"   # worth knowing
PS_HIGH = "#EF9239"   # one real finding
PS_BAD = "#E75142"    # act on this
IVORY = "#F4EBD8"     # the lantern glass, warm paper
BRASS = "#C9973F"     # the house gold, as metal
INK = "#1E1612"       # eyes, mouth: warm near-black, never pure

# ------------------------------------------------------------------ moods --
# eyes:  open | look | look_l | look_r | look_up | wide | content (closed, smiling) | happy (^ ^) | shut
# mouth: smile | grin | flat | wobble | o
# brows: none | curious | worried | alarm | up
MOODS = {
    #           lamp      lamp_w  glass_glow eyes       mouth     brows      tilt cheeks
    "calm":    (PS_GOOD,  2.4,    0.10,     "open",    "smile",  "none",    0.0, True),
    "blink":   (PS_GOOD,  2.4,    0.10,     "content", "smile",  "none",    0.0, True),
    "happy":   (PS_GOOD,  2.8,    0.14,     "happy",   "grin",   "none",    0.0, True),
    "curious": (PS_WARN,  2.4,    0.14,     "look",    "flat",   "curious", 5.0, True),
    "wary":    (PS_HIGH,  2.8,    0.20,     "open",    "wobble", "worried", 0.0, False),
    "alarm":   (PS_BAD,   3.4,    0.55,     "wide",    "o",      "alarm",   0.0, False),
    "sleepy":  (None,     0.0,    0.0,      "shut",    "flat",   "none",   -7.0, False),
    # ANIMATION FRAMES. Not moods of their own: the firmware cuts to these
    # for a beat (ph_mood_frame) so the keeper looks alive without a video's
    # worth of flash. A glance either way while calm, and the lamp flaring
    # while alarmed - the flare is the lighthouse doing its one job.
    "look_l":  (PS_GOOD,  2.4,    0.10,     "look_l",  "smile",  "none",    0.0, True),
    "look_r":  (PS_GOOD,  2.4,    0.10,     "look_r",  "smile",  "none",    0.0, True),
    # Up, for the watches at the top of the ring: the beam passes over the
    # keeper's own head there, and left or right would be the wrong answer.
    "look_up": (PS_GOOD,  2.4,    0.10,     "look_up", "smile",  "none",    0.0, True),
    "alarm_flash": (PS_BAD, 7.5,  0.95,     "wide",    "o",      "alarm",   0.0, False),
    # IDLE SCENES. Little things the keeper does on its own in a quiet room,
    # so it reads as a character rather than an icon. Each is a pair of
    # frames the firmware alternates (ph_mood_frame), only while calm.
    "listen_a": (PS_GOOD, 2.4,    0.10,     "content", "smile",  "none",    0.0, True),
    "listen_b": (PS_GOOD, 2.4,    0.10,     "look_r",  "smile",  "none",    0.0, True),
    "beam_l":  (PS_GOOD,  4.0,    0.14,     "look_l",  "smile",  "none",    0.0, True),
    "beam_r":  (PS_GOOD,  4.0,    0.14,     "look_r",  "smile",  "none",    0.0, True),
    "sparkle": (PS_GOOD,  2.8,    0.14,     "happy",   "grin",   "none",    0.0, True),
    "tea_a":   (PS_GOOD,  2.4,    0.10,     "content", "none",   "none",    0.0, True),
    "tea_b":   (PS_GOOD,  2.4,    0.10,     "open",    "smile",  "none",    0.0, True),
    "read_a":  (PS_GOOD,  2.4,    0.10,     "down",    "smile",  "none",    0.0, True),
    "read_b":  (PS_GOOD,  2.4,    0.10,     "content", "smile",  "none",    0.0, True),
    "radar_a": (PS_GOOD,  3.2,    0.12,     "open",    "smile",  "none",    0.0, True),
    "radar_b": (PS_GOOD,  3.2,    0.12,     "open",    "smile",  "none",    0.0, True),
    "cheer_a": (PS_GOOD,  3.0,    0.16,     "happy",   "grin",   "none",    0.0, True),
    "cheer_b": (PS_GOOD,  3.0,    0.16,     "happy",   "grin",   "none",    0.0, True),
    "sleepy_z1": (None,   0.0,    0.0,      "shut",    "flat",   "none",   -7.0, False),
    "sleepy_z2": (None,   0.0,    0.0,      "shut",    "flat",   "none",   -7.0, False),
    "wary_b":  (PS_HIGH,  2.8,    0.20,     "look_l",  "wobble", "worried", 0.0, False),
    "curious_b": (PS_WARN, 2.5,   0.15,     "up_r",    "flat",   "curious", -4.0, True),
    # The boot splash opens on this: lamp out, eyes shut, about to wake.
    "wake":    (None,     0.0,    0.0,      "content", "smile",  "none",    0.0, False),
    # DETECTOR FAMILIES, for the drawer's cards: the keeper with the kit of
    # each kind of listening. Bluetooth reuses listen_b (the headphones).
    "dom_wifi":  (PS_GOOD, 2.4,   0.10,     "open",    "smile",  "none",    0.0, True),
    "dom_rf":    (PS_GOOD, 2.4,   0.10,     "look_r",  "smile",  "none",    0.0, True),
    "dom_audio": (PS_GOOD, 2.4,   0.10,     "content", "smile",  "none",    0.0, True),
    "dom_net":   (PS_GOOD, 2.4,   0.10,     "open",    "smile",  "none",    0.0, True),
    "dom_air":   (PS_GOOD, 2.4,   0.10,     "look",    "smile",  "none",    0.0, True),
    "dom_train": (PS_GOOD, 2.4,   0.10,     "happy",   "grin",   "none",    0.0, True),
    "dom_system": (PS_GOOD, 2.4,  0.10,     "open",    "smile",  "none",    0.0, True),
}

# What each scene frame carries besides the face.
PROPS = {
    "listen_a": "phones",
    "listen_b": "phones",
    "beam_l": "beam_l",
    "beam_r": "beam_r",
    "sparkle": "sparkle",
    "tea_a": "tea_up", "tea_b": "tea_down",
    "read_a": "book", "read_b": "book",
    "radar_a": "radar_small", "radar_b": "radar_big",
    "cheer_a": "confetti_1", "cheer_b": "confetti_2",
    "sleepy_z1": "z_one", "sleepy_z2": "z_two",
    "curious_b": "question",
    "dom_wifi": "wifi", "dom_rf": "dish", "dom_audio": "trumpet",
    "dom_net": "orbit", "dom_air": "propeller", "dom_train": "mortarboard",
    "dom_system": "gear",
}

# ------------------------------------------------------------ in-betweens --
# MOTION, NOT TWO POSES. Everything above moves by cutting between two
# frames: tea up, tea down. That reads as a slide show. These are the frames
# in between - an arm on its way up, a cup half raised, eyes half open, the
# beam at each bearing as it comes round - so the firmware can play a short
# run of them (ph_mood_frame) and the keeper is seen to DO the thing.
#
# They are frames of the moods above, never moods of their own, and each is
# lit in the colour of the mood it belongs to: the lamp is the verdict, and
# an in-between that changed its colour would change what the face says.
#
# Rendered by name (`make -C tools/avatar MOODS="hello_1 hello_2"`), so adding
# one does not re-render, and so does not disturb, a frame already committed.
MOODS.update({
    #             lamp      lamp_w  glow  eyes       mouth     brows      tilt  cheeks
    # The hello: the arm comes up, and waves.
    "hello_1":   (PS_GOOD,  2.5,   0.11, "open",    "smile",  "none",    0.0,  True),
    "hello_2":   (PS_GOOD,  2.7,   0.13, "happy",   "grin",   "none",    0.0,  True),
    "wave_a":    (PS_GOOD,  2.8,   0.14, "happy",   "grin",   "none",    2.5,  True),
    "wave_c":    (PS_GOOD,  2.8,   0.14, "happy",   "grin",   "none",   -2.5,  True),
    "sparkle_b": (PS_GOOD,  2.8,   0.14, "happy",   "grin",   "none",    2.5,  True),
    # Waking, for the splash: the lamp catches before the eyes are open.
    "wake_1":    (PS_GOOD,  0.7,   0.03, "half",    "flat",   "none",   -3.0,  False),
    "wake_2":    (PS_GOOD,  1.7,   0.07, "open",    "smile",  "none",    0.0,  True),
    # Half a blink, and the frame a change of expression passes through.
    "blink_half": (PS_GOOD, 2.4,   0.10, "half",    "smile",  "none",    0.0,  True),
    # Tea: the cup starts low, comes up, and there is a moment afterwards.
    "tea_lo":    (PS_GOOD,  2.4,   0.10, "open",    "smile",  "none",    0.0,  True),
    "tea_mid":   (PS_GOOD,  2.4,   0.10, "open",    "smile",  "none",    0.0,  True),
    "tea_ahh":   (PS_GOOD,  2.6,   0.12, "happy",   "smile",  "none",    0.0,  True),
    # The beam coming round the front, and the eyes going with it.
    "beam_fl":   (PS_GOOD,  4.0,   0.14, "look_l",  "smile",  "none",    0.0,  True),
    "beam_f":    (PS_GOOD,  4.4,   0.16, "open",    "smile",  "none",    0.0,  True),
    "beam_fr":   (PS_GOOD,  4.0,   0.14, "look_r",  "smile",  "none",    0.0,  True),
    # The radar ring leaving the foot and fading.
    "radar_0":   (PS_GOOD,  3.4,   0.13, "open",    "smile",  "none",    0.0,  True),
    "radar_c":   (PS_GOOD,  2.8,   0.11, "open",    "smile",  "none",    0.0,  True),
    # Reading: the eyes follow a line, and a page turns.
    "read_l":    (PS_GOOD,  2.4,   0.10, "down_l",  "smile",  "none",    0.0,  True),
    "read_r":    (PS_GOOD,  2.4,   0.10, "down_r",  "smile",  "none",    0.0,  True),
    "read_turn": (PS_GOOD,  2.4,   0.10, "down",    "smile",  "none",    0.0,  True),
    # Listening: nodding to whatever is on the headphones.
    "listen_l":  (PS_GOOD,  2.4,   0.10, "content", "smile",  "none",    3.5,  True),
    "listen_r":  (PS_GOOD,  2.4,   0.10, "content", "smile",  "none",   -3.5,  True),
    # The cheer has a crouch in it, so the arms-up frame reads as a jump.
    "cheer_dn":  (PS_GOOD,  3.0,   0.16, "happy",   "grin",   "none",    0.0,  True),
    # An alarm starts with a flinch, and the flare has a way up and down.
    "alarm_in":  (PS_BAD,   3.4,   0.55, "wide",    "o",      "alarm",   0.0,  False),
    "alarm_mid": (PS_BAD,   5.4,   0.75, "wide",    "o",      "alarm",   0.0,  False),
    # Wary looks the other way too, and cannot keep its hands still.
    "wary_c":    (PS_HIGH,  2.8,   0.20, "look_r",  "wobble", "worried", 0.0,  False),
    # Asleep: the z's drift off, and it can be seen falling asleep.
    "sleepy_z3": (None,     0.0,   0.0,  "shut",    "flat",   "none",   -7.0,  False),
    "yawn":      (None,     0.0,   0.0,  "shut",    "o",      "none",   -3.0,  False),
})
PROPS.update({
    "sparkle_b": "sparkle_2",
    "tea_lo": "tea_down", "tea_mid": "tea_mid", "tea_ahh": "tea_down",
    "beam_fl": "beam_fl", "beam_f": "beam_f", "beam_fr": "beam_fr",
    "radar_0": "radar_0", "radar_c": "radar_fade",
    "read_l": "book", "read_r": "book", "read_turn": "book_turn",
    "listen_l": "phones_note_a", "listen_r": "phones_note_b",
    "cheer_dn": "confetti_3",
    "sleepy_z3": "z_three",
})
# Squash about the foot, (across, up): a crouch is wider and shorter. Never a
# lift - the sprite's box ends just above the lamp, so a keeper that left the
# ground would lose the top of its head. The firmware moves the picture.
XFORM = {
    "hello_1": (1.02, 0.97),
    "wake_1": (1.03, 0.95),
    "cheer_dn": (1.05, 0.91),
    "alarm_in": (1.04, 0.94),
}
# Where the beam points, in degrees round from straight at the camera.
BEAM_AT = {"beam_l": -90.0, "beam_fl": -45.0, "beam_f": 0.0, "beam_fr": 45.0,
           "beam_r": 90.0}

# ------------------------------------------------------------ more scenes --
# FIVE MORE THINGS THE KEEPER DOES IN A QUIET ROOM, and a smoother sweep of
# the beam. Each is a run of frames with the motion IN it - a boat that comes
# round the foot from behind and sails on, a moth that goes round the lamp -
# because at a hundred and sixteen pixels two poses read as a jump and a path
# reads as a thing moving.
#
# The same rules as every other frame. The lamp stays the colour of the mood
# the frame belongs to, which is calm. And nothing in a scene is a verdict
# colour: the boat is wood and canvas, the flags are sky blue, the bubbles
# are soap. Red or amber beside a calm lamp would be the picture arguing
# with the word under it.
MOODS.update({
    #             lamp      lamp_w  glow  eyes       mouth     brows      tilt  cheeks
    # A SHIP GOES BY. A lighthouse is for ships, and it watches this one all
    # the way past: out from behind the foot, across the front, and away.
    "ship_1":    (PS_GOOD,  2.4,   0.10, "down_l",  "smile",  "none",    0.0,  True),
    "ship_2":    (PS_GOOD,  2.4,   0.10, "down_l",  "smile",  "none",    0.0,  True),
    "ship_3":    (PS_GOOD,  2.4,   0.10, "down_l",  "smile",  "none",    0.0,  True),
    "ship_4":    (PS_GOOD,  2.4,   0.10, "down",    "smile",  "none",    0.0,  True),
    "ship_5":    (PS_GOOD,  2.4,   0.10, "down",    "smile",  "none",    0.0,  True),
    "ship_6":    (PS_GOOD,  2.4,   0.10, "down_r",  "smile",  "none",    0.0,  True),
    "ship_7":    (PS_GOOD,  2.5,   0.11, "down_r",  "smile",  "none",    0.0,  True),
    "ship_8":    (PS_GOOD,  2.6,   0.12, "down_r",  "grin",   "none",    0.0,  True),
    # A MOTH AT THE LAMP, going round it, and the eyes going round after it.
    "moth_1":    (PS_GOOD,  2.6,   0.11, "up_l",    "smile",  "none",    0.0,  True),
    "moth_2":    (PS_GOOD,  2.6,   0.11, "up_l",    "smile",  "none",    0.0,  True),
    "moth_3":    (PS_GOOD,  2.6,   0.11, "look_up", "smile",  "none",    0.0,  True),
    "moth_4":    (PS_GOOD,  2.6,   0.11, "look_up", "smile",  "none",    0.0,  True),
    "moth_5":    (PS_GOOD,  2.6,   0.11, "up_r",    "smile",  "none",    0.0,  True),
    "moth_6":    (PS_GOOD,  2.6,   0.11, "up_r",    "smile",  "none",    0.0,  True),
    # BUBBLES: blown, drifting up past the glass, and one going pop.
    "bub_1":     (PS_GOOD,  2.4,   0.10, "open",    "o",      "none",    0.0,  True),
    "bub_2":     (PS_GOOD,  2.4,   0.10, "open",    "o",      "none",    0.0,  True),
    "bub_3":     (PS_GOOD,  2.4,   0.10, "look_up", "o",      "none",    0.0,  True),
    "bub_4":     (PS_GOOD,  2.4,   0.10, "up_r",    "o",      "none",    0.0,  True),
    "bub_5":     (PS_GOOD,  2.4,   0.10, "up_r",    "o",      "none",    0.0,  True),
    "bub_6":     (PS_GOOD,  2.7,   0.13, "happy",   "grin",   "none",    0.0,  True),
    # A SNEEZE. It builds, it goes, and the lamp jumps with it. The lamp
    # only ever gets brighter: a lamp that went out for a beat would be the
    # face of a device that has stopped listening.
    "sneeze_1":  (PS_GOOD,  2.0,   0.08, "half",    "o",      "up",     -3.0,  True),
    "sneeze_2":  (PS_GOOD,  4.4,   0.18, "squeeze", "o",      "none",    0.0,  True),
    "sneeze_3":  (PS_GOOD,  2.4,   0.10, "wide",    "flat",   "none",    0.0,  True),
    # THE BEAM, at the bearings between the five it already had, so it comes
    # round in eighths of the half turn and not in quarters.
    "beam_l2":   (PS_GOOD,  4.0,   0.14, "look_l",  "smile",  "none",    0.0,  True),
    "beam_fl2":  (PS_GOOD,  4.2,   0.15, "look_hl", "smile",  "none",    0.0,  True),
    "beam_fr2":  (PS_GOOD,  4.2,   0.15, "look_hr", "smile",  "none",    0.0,  True),
    "beam_r2":   (PS_GOOD,  4.0,   0.14, "look_r",  "smile",  "none",    0.0,  True),
    # SIGNAL FLAGS: semaphore, which is how a keeper talks to a ship. Four
    # positions, held, because that is what semaphore is.
    "flag_a":    (PS_GOOD,  2.4,   0.10, "open",    "smile",  "none",    0.0,  True),
    "flag_b":    (PS_GOOD,  2.4,   0.10, "look_r",  "smile",  "none",    2.0,  True),
    "flag_c":    (PS_GOOD,  2.4,   0.10, "look_l",  "smile",  "none",   -2.0,  True),
    "flag_d":    (PS_GOOD,  2.7,   0.13, "happy",   "grin",   "none",    0.0,  True),
})
PROPS.update({k: k for k in MOODS
              if k.split("_")[0] in ("ship", "moth", "bub", "flag")})
PROPS.update({"sneeze_2": "puff", "beam_l2": "beam_l2", "beam_fl2": "beam_fl2",
              "beam_fr2": "beam_fr2", "beam_r2": "beam_r2"})
XFORM.update({"sneeze_2": (1.06, 0.91)})
BEAM_AT.update({"beam_l2": -67.5, "beam_fl2": -22.5, "beam_fr2": 22.5,
                "beam_r2": 67.5})
# Where the boat is on its way round the foot, in degrees from dead ahead:
# behind the tower past 90 either way. Evenly spaced ACROSS THE GLASS rather
# than round the circle, so it moves the same distance every frame.
SHIP_AT = {"ship_1": -128.0, "ship_2": -78.0, "ship_3": -42.0, "ship_4": -14.0,
           "ship_5": 14.0, "ship_6": 42.0, "ship_7": 78.0, "ship_8": 128.0}
# ...and the moth on its way round the lamp.
MOTH_AT = {"moth_1": -150.0, "moth_2": -90.0, "moth_3": -30.0, "moth_4": 30.0,
           "moth_5": 90.0, "moth_6": 150.0}


def bubble_at(age):
    """Where a bubble is, and how big, `age` frames after it left the mouth:
    straight up between the eyes at first - a bubble over an eye is an eye
    with a ring round it - then away to the side as it clears the glass."""
    return (0.02 + 0.03 * age * age,
            0.99 + 0.27 * age,
            0.07 + 0.024 * age)


# frame -> (the ages of the bubbles afloat, the age of one that just burst)
BUBBLES = {"bub_1": ((0,), None), "bub_2": ((1,), None), "bub_3": ((2, 0), None),
           "bub_4": ((3, 1), None), "bub_5": ((4, 2, 0), None),
           "bub_6": ((3, 1), 5)}
# The lantern has no arms, so it has no flags: tools/avatar/to_lvgl.py gives
# it frames it already has for these.
# WORTH A LOOK. The face most rooms settle on, and it had two poses. Now it
# looks: about, at its own question mark, and through a magnifying glass.
# Yellow lamp, every one: these are frames of "curious".
MOODS.update({
    #             lamp      lamp_w  glow  eyes       mouth     brows      tilt  cheeks
    "cur_l":     (PS_WARN,  2.4,   0.14, "look_l",  "flat",   "curious", -4.0, True),
    "cur_r":     (PS_WARN,  2.4,   0.14, "look_r",  "flat",   "curious",  4.0, True),
    "cur_blink": (PS_WARN,  2.4,   0.14, "content", "flat",   "none",     5.0, True),
    "cur_q1":    (PS_WARN,  2.5,   0.15, "up_r",    "flat",   "curious", -2.0, True),
    "cur_q3":    (PS_WARN,  2.6,   0.16, "up_r",    "o",      "curious", -5.0, True),
    "search_1":  (PS_WARN,  2.4,   0.14, "down_r",  "flat",   "none",     0.0, True),
    "search_2":  (PS_WARN,  2.4,   0.14, "look_r",  "flat",   "none",     1.0, True),
    "search_3":  (PS_WARN,  2.8,   0.17, "mag_r",   "o",      "none",     3.0, True),
    "search_4":  (PS_WARN,  2.8,   0.17, "mag_l",   "o",      "none",    -3.0, True),
})
PROPS.update({
    "cur_q1": "question_lo", "cur_q3": "question_tip",
    "search_1": "lens_1", "search_2": "lens_2",
    "search_3": "lens_3", "search_4": "lens_3",
})
# MORE LIFE IN EVERY MOOD, the calm one and the ones nobody wants to see.
MOODS.update({
    #             lamp      lamp_w  glow  eyes       mouth     brows      tilt  cheeks
    # Wary: a look overhead, a shiver, and one hard blink.
    "wary_up":   (PS_HIGH,  3.0,   0.22, "look_up", "wobble", "worried",  0.0, False),
    "wary_sh1":  (PS_HIGH,  2.8,   0.20, "wide",    "wobble", "worried",  2.0, False),
    "wary_sh2":  (PS_HIGH,  2.8,   0.20, "wide",    "wobble", "worried", -2.0, False),
    "wary_blink": (PS_HIGH, 2.8,   0.20, "content", "wobble", "worried",  0.0, False),
    # Alarm: it waves its arms, and says it with a mark.
    "alarm_l":   (PS_BAD,   3.4,   0.55, "wide",    "o",      "alarm",   -4.0, False),
    "alarm_r":   (PS_BAD,   3.4,   0.55, "wide",    "o",      "alarm",    4.0, False),
    "alarm_ex":  (PS_BAD,   3.4,   0.55, "wide",    "o",      "alarm",    0.0, False),
    "alarm_ex2": (PS_BAD,   3.4,   0.55, "wide",    "o",      "alarm",   -3.0, False),
    # Asleep: it breathes, nods, and a bubble comes and goes at its nose.
    "sleepy_out": (None,    0.0,   0.0,  "shut",    "flat",   "none",    -7.0, False),
    "sleepy_nod": (None,    0.0,   0.0,  "shut",    "flat",   "none",   -7.0, False),
    "snore_1":   (None,     0.0,   0.0,  "shut",    "flat",   "none",    -7.0, False),
    "snore_2":   (None,     0.0,   0.0,  "shut",    "flat",   "none",    -7.0, False),
    "snore_3":   (None,     0.0,   0.0,  "shut",    "o",      "none",    -7.0, False),
    # The cheer sways.
    "cheer_l":   (PS_GOOD,  3.0,   0.16, "happy",   "grin",   "none",    -3.0, True),
    "cheer_r":   (PS_GOOD,  3.0,   0.16, "happy",   "grin",   "none",     3.0, True),
    # A dance, to its own headphones.
    "dance_1":   (PS_GOOD,  2.8,   0.14, "happy",   "smile",  "none",     3.0, True),
    "dance_2":   (PS_GOOD,  2.8,   0.14, "content", "smile",  "none",     0.0, True),
    "dance_3":   (PS_GOOD,  2.8,   0.14, "happy",   "smile",  "none",    -3.0, True),
    "dance_4":   (PS_GOOD,  2.8,   0.14, "happy",   "grin",   "none",     0.0, True),
    # Juggling: three balls, one ring of them round the face.
    "juggle_1":  (PS_GOOD,  2.4,   0.10, "up_r",    "smile",  "none",     0.0, True),
    "juggle_2":  (PS_GOOD,  2.4,   0.10, "look_up", "smile",  "none",     0.0, True),
    "juggle_3":  (PS_GOOD,  2.4,   0.10, "up_l",    "smile",  "none",     0.0, True),
    "juggle_4":  (PS_GOOD,  2.4,   0.10, "look_up", "smile",  "none",     0.0, True),
    # A shooting star, and the eyes go with it.
    "star_1":    (PS_GOOD,  2.4,   0.10, "up_r",    "smile",  "none",     0.0, True),
    "star_2":    (PS_GOOD,  2.4,   0.10, "look_up", "smile",  "none",     0.0, True),
    "star_3":    (PS_GOOD,  2.4,   0.10, "up_l",    "smile",  "none",     0.0, True),
    "star_4":    (PS_GOOD,  2.4,   0.10, "look_l",  "grin",   "none",     0.0, True),
})
PROPS.update({
    "alarm_ex": "bang", "alarm_ex2": "bang_big",
    "sleepy_out": "z_one", "sleepy_nod": "z_two",
    "snore_1": "snore_s", "snore_2": "snore_m", "snore_3": "snore_l",
    "cheer_l": "confetti_1", "cheer_r": "confetti_2",
    "dance_1": "phones_note_a", "dance_2": "phones",
    "dance_3": "phones_note_b", "dance_4": "phones",
    "juggle_1": "balls_0", "juggle_2": "balls_1",
    "juggle_3": "balls_2", "juggle_4": "balls_3",
    "star_1": "star_a", "star_2": "star_b", "star_3": "star_c", "star_4": "star_d",
})
XFORM.update({
    "sleepy_out": (1.0, 0.965), "snore_3": (1.0, 0.97), "sleepy_nod": (1.0, 0.92),
    "dance_2": (1.0, 0.94), "dance_4": (1.0, 0.94),
    "alarm_l": (1.0, 0.98), "alarm_r": (1.0, 0.98),
})
# Halfway places, for the things that travel: a ball that jumped thirty
# degrees at a time, a star that crossed the roof in four.
MOODS.update({
    "juggle_1b": (PS_GOOD,  2.4,   0.10, "up_r",    "smile",  "none",     0.0, True),
    "juggle_2b": (PS_GOOD,  2.4,   0.10, "look_up", "smile",  "none",     0.0, True),
    "juggle_3b": (PS_GOOD,  2.4,   0.10, "up_l",    "smile",  "none",     0.0, True),
    "juggle_4b": (PS_GOOD,  2.4,   0.10, "look_up", "smile",  "none",     0.0, True),
    "juggle_1a": (PS_GOOD,  2.4,   0.10, "up_r", "smile", "none", 0.0, True),
    "juggle_1c": (PS_GOOD,  2.4,   0.10, "up_r", "smile", "none", 0.0, True),
    "juggle_2a": (PS_GOOD,  2.4,   0.10, "look_up", "smile", "none", 0.0, True),
    "juggle_2c": (PS_GOOD,  2.4,   0.10, "look_up", "smile", "none", 0.0, True),
    "juggle_3a": (PS_GOOD,  2.4,   0.10, "up_l", "smile", "none", 0.0, True),
    "juggle_3c": (PS_GOOD,  2.4,   0.10, "up_l", "smile", "none", 0.0, True),
    "juggle_4a": (PS_GOOD,  2.4,   0.10, "look_up", "smile", "none", 0.0, True),
    "juggle_4c": (PS_GOOD,  2.4,   0.10, "look_up", "smile", "none", 0.0, True),
    "star_1b":   (PS_GOOD,  2.4,   0.10, "up_r",    "smile",  "none",     0.0, True),
    "star_2b":   (PS_GOOD,  2.4,   0.10, "look_up", "smile",  "none",     0.0, True),
    "star_3b":   (PS_GOOD,  2.4,   0.10, "up_l",    "grin",   "none",     0.0, True),
    "search_2b": (PS_WARN,  2.6,   0.15, "look_r",  "flat",   "none",     2.0, True),
    "snore_1b":  (None,     0.0,   0.0,  "shut",    "flat",   "none",    -7.0, False),
    "snore_2b":  (None,     0.0,   0.0,  "shut",    "flat",   "none",    -7.0, False),
})
PROPS.update({
    "juggle_1b": "balls_0b", "juggle_2b": "balls_1b",
    "juggle_3b": "balls_2b", "juggle_4b": "balls_3b",
    "juggle_1a": "balls_0a",
    "juggle_1c": "balls_0c",
    "juggle_2a": "balls_1a",
    "juggle_2c": "balls_1c",
    "juggle_3a": "balls_2a",
    "juggle_3c": "balls_2c",
    "juggle_4a": "balls_3a",
    "juggle_4c": "balls_3c",
    "star_1b": "star_ab", "star_2b": "star_bc", "star_3b": "star_cd",
    "search_2b": "lens_2b", "snore_1b": "snore_sm", "snore_2b": "snore_ml",
})
# A bubble at the nose of something asleep, and how big it has got.
SNORE = {"snore_s": 0.09, "snore_sm": 0.12, "snore_m": 0.15, "snore_ml": 0.18,
         "snore_l": 0.21}
# Twelve steps round, three balls four apart, so four frames go round for ever.
BALLS = {"balls_%d" % i: i for i in range(4)}
BALLS.update({"balls_%d%s" % (i, c): i + part for i in range(4)
              for c, part in (("a", 0.25), ("b", 0.5), ("c", 0.75))})
# The star: where its head is, over the roof from right to left.
STARS = {"star_a": (0.74, 2.36), "star_b": (0.30, 2.30), "star_c": (-0.34, 2.16),
         "star_d": (-0.76, 1.94),
         "star_ab": (0.52, 2.34), "star_bc": (-0.02, 2.24), "star_cd": (-0.55, 2.06)}

# The magnifying glass: its middle, and how far its handle's end is from it.
# Laid out on the globe, like the face; over the keeper's eye at the last.
LENS_AT = {"lens_1": ((0.56, 0.74), (0.05, -0.40)),
           "lens_2": ((0.56, 0.98), (0.12, -0.43)),
           "lens_2b": ((0.47, 1.14), (0.16, -0.42)),
           "lens_3": ((0.38, 1.30), (0.20, -0.42))}

V2_ONLY = {"flag_a", "flag_b", "flag_c", "flag_d"}

# The frames the sprite crop is computed from. Scene props must fit inside
# it rather than widen it - a crop that grows for a pair of headphones
# shrinks the keeper on every other frame.
CORE = ["calm", "blink", "happy", "curious", "wary", "alarm", "sleepy"]

# ------------------------------------------------------------- geometry ----
# The glass is an ellipsoid; the face is drawn ON it, so every face part asks
# where the surface is rather than guessing a depth.
A, B, C = 1.0, 0.88, 0.95      # semi-axes x, y, z
ZC = 1.25                      # centre height


def surface(x, z, lift=0.0):
    """Point on the FRONT of the glass (camera is at -Y), pushed out by lift
    along the normal."""
    u = 1.0 - (x / A) ** 2 - ((z - ZC) / C) ** 2
    y = -B * math.sqrt(max(u, 1e-6))
    n = Vector((x / A ** 2, y / B ** 2, (z - ZC) / C ** 2)).normalized()
    return Vector((x, y, z)) + n * lift, n


# ------------------------------------------------------------- materials ---
def principled(name, base, metallic=0.0, rough=0.5, emit=None, emit_w=0.0,
               sss=0.0, coat=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    p = m.node_tree.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*hex_rgb(base), 1.0)
    p.inputs["Metallic"].default_value = metallic
    p.inputs["Roughness"].default_value = rough
    if sss:
        p.inputs["Subsurface Weight"].default_value = sss
        p.inputs["Subsurface Radius"].default_value = (0.6, 0.35, 0.2)
        p.inputs["Subsurface Scale"].default_value = 0.15
    if coat:
        p.inputs["Coat Weight"].default_value = coat
        p.inputs["Coat Roughness"].default_value = 0.08
    if emit:
        p.inputs["Emission Color"].default_value = (*hex_rgb(emit), 1.0)
        p.inputs["Emission Strength"].default_value = emit_w
    return m


def emissive(name, colour, strength):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Color"].default_value = (*hex_rgb(colour), 1.0)
    em.inputs["Strength"].default_value = strength
    nt.links.new(em.outputs[0], out.inputs[0])
    return m


def mix_hex(a, b, t):
    a = [int(a.lstrip("#")[i:i + 2], 16) for i in (0, 2, 4)]
    b = [int(b.lstrip("#")[i:i + 2], 16) for i in (0, 2, 4)]
    return "#" + "".join("%02X" % round(x + (y - x) * t) for x, y in zip(a, b))


# ------------------------------------------------------------- builders ----
def smooth(obj, subdiv=2):
    for f in obj.data.polygons:
        f.use_smooth = True
    if subdiv:
        m = obj.modifiers.new("sub", "SUBSURF")
        m.levels = subdiv
        m.render_levels = subdiv
    return obj


def link(obj, coll):
    for c in obj.users_collection:
        c.objects.unlink(obj)
    coll.objects.link(obj)
    return obj


def uv_sphere(name, loc, scale, mat, coll, seg=48, rings=24):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=seg, ring_count=rings,
                                         location=loc)
    o = bpy.context.active_object
    o.name = name
    o.scale = scale
    o.data.materials.append(mat)
    for f in o.data.polygons:
        f.use_smooth = True
    return link(o, coll)


def torus(name, z, major, minor, mat, coll, sy=B / A):
    bpy.ops.mesh.primitive_torus_add(major_radius=major, minor_radius=minor,
                                     major_segments=96, minor_segments=24,
                                     location=(0, 0, z))
    o = bpy.context.active_object
    o.name = name
    o.scale = (1.0, sy, 1.0)
    o.data.materials.append(mat)
    for f in o.data.polygons:
        f.use_smooth = True
    return link(o, coll)


def stroke(name, pts2d, width, mat, coll, lift=0.03):
    """A line drawn on the glass: 2D (x, z) points projected onto the
    surface, bevelled into a round tube. Used for mouths, brows and closed
    eyes, which is why they all have the same pen weight."""
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions = "3D"
    cu.bevel_depth = width
    cu.bevel_resolution = 6
    cu.use_fill_caps = True
    sp = cu.splines.new("POLY")
    sp.points.add(len(pts2d) - 1)
    for i, (x, z) in enumerate(pts2d):
        p, _ = surface(x, z, lift)
        sp.points[i].co = (p.x, p.y, p.z, 1.0)
    o = bpy.data.objects.new(name, cu)
    o.data.materials.append(mat)
    coll.objects.link(o)
    return o


def arc(cx, cz, rx, rz, a0, a1, n=28):
    """Points on an elliptical arc, angles in degrees, 0 = right, CCW."""
    out = []
    for i in range(n + 1):
        t = math.radians(a0 + (a1 - a0) * i / n)
        out.append((cx + rx * math.cos(t), cz + rz * math.sin(t)))
    return out


def on_glass(obj, x, z, lift):
    """Seat an object on the glass, facing out along the normal."""
    p, n = surface(x, z, lift)
    obj.location = p
    obj.rotation_mode = "QUATERNION"
    obj.rotation_quaternion = (-n).to_track_quat("Y", "Z")


# ----------------------------------------------------------------- scene ---
def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def build_world():
    sc = bpy.context.scene
    w = bpy.data.worlds.new("studio")
    sc.world = w
    w.use_nodes = True
    nt = w.node_tree
    bg = nt.nodes["Background"]
    env = nt.nodes.new("ShaderNodeTexEnvironment")
    hdr = os.path.join(os.path.dirname(bpy.app.binary_path), "..", "Resources",
                       "%d.%d" % bpy.app.version[:2], "datafiles",
                       "studiolights", "world", "studio.exr")
    try:
        env.image = bpy.data.images.load(os.path.normpath(hdr))
        nt.links.new(env.outputs["Color"], bg.inputs["Color"])
        bg.inputs["Strength"].default_value = 0.55
    except RuntimeError:
        bg.inputs["Color"].default_value = (0.35, 0.32, 0.28, 1.0)
        bg.inputs["Strength"].default_value = 0.6


def build_lights():
    def area(name, loc, target, energy, size, colour):
        d = bpy.data.lights.new(name, "AREA")
        d.energy = energy
        d.size = size
        d.color = hex_rgb(colour)
        o = bpy.data.objects.new(name, d)
        o.location = loc
        direction = Vector(target) - Vector(loc)
        o.rotation_mode = "QUATERNION"
        o.rotation_quaternion = direction.to_track_quat("-Z", "Y")
        bpy.context.scene.collection.objects.link(o)

    area("key", (-3.5, -5.0, 4.5), (0, 0, 1.3), 900, 4.0, "#FFF1DC")
    area("fill", (4.5, -4.0, 1.5), (0, 0, 1.2), 260, 5.0, "#FFE9CF")
    # The rim matters more than anything else here: on a true-black AMOLED a
    # character with no edge light is a face floating in nothing.
    area("rim_l", (-3.0, 4.0, 3.2), (0, 0, 1.4), 1100, 2.5, "#FFD9A0")
    area("rim_r", (3.0, 4.0, 3.2), (0, 0, 1.4), 1100, 2.5, "#FFD9A0")


def build_camera():
    cam = bpy.data.cameras.new("cam")
    cam.lens = 70
    o = bpy.data.objects.new("cam", cam)
    # v2 is a whole lighthouse, taller than the v1 lantern: frame it wider.
    target = Vector((0, 0, 1.36)) if STYLE == "v1" else Vector((0, 0, 1.42))
    o.location = target + (Vector((0, -6.4, 1.05)) if STYLE == "v1"
                           else Vector((0, -6.9, 1.10)))
    o.rotation_mode = "QUATERNION"
    o.rotation_quaternion = (target - o.location).to_track_quat("-Z", "Y")
    bpy.context.scene.collection.objects.link(o)
    bpy.context.scene.camera = o


def build_body(coll, mood):
    lamp, lamp_w, glow_w, *_ = MOODS[mood]
    tint = lamp or "#8A847C"
    # The glass glows from inside in WARM lamplight, only nudged towards the
    # state colour. A glass tinted the full state colour turned the calm
    # keeper mint; the state is the lamp's job, the glass just agrees.
    urgent = lamp == PS_BAD
    inner = mix_hex("#FFD9A0", tint, 0.75 if urgent else 0.30) if lamp else None
    glass = principled("glass", mix_hex(IVORY, tint, 0.14 if urgent else 0.04)
                       if lamp else IVORY,
                       rough=0.38, sss=0.25, coat=0.6,
                       emit=inner, emit_w=glow_w)
    if not lamp:
        # Unlit: the same glass, a shade greyer. Not dark - the keeper is
        # asleep, not broken, and must still read on black.
        glass.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (
            *hex_rgb("#D8D2C8"), 1.0)
    brass = principled("brass", BRASS, metallic=1.0, rough=0.28)
    brass_dark = principled("brass_dark", "#9C7230", metallic=1.0, rough=0.35)
    base_paint = principled("base", "#EFE6D3", rough=0.45, coat=0.3)

    uv_sphere("glass", (0, 0, ZC), (A, B, C), glass, coll, seg=96, rings=48)

    # The gallery: the railing round a real lighthouse's lamp room, here the
    # collar the glass sits in.
    z = ZC - 0.66
    s = math.sqrt(1 - (0.66 / C) ** 2)
    torus("gallery", z, A * s + 0.02, 0.075, brass, coll)

    # The tower stub it stands on, tapered like the real thing, with one
    # brass band. Straight-sided, it read as a jar.
    bpy.ops.mesh.primitive_cone_add(vertices=96, radius1=0.72, radius2=0.54,
                                    depth=0.52, location=(0, 0, 0.28))
    t = bpy.context.active_object
    t.name = "tower"
    t.scale = (1.0, B / A, 1.0)
    t.data.materials.append(base_paint)
    bev = t.modifiers.new("bevel", "BEVEL")
    bev.width = 0.08
    bev.segments = 6
    smooth(t, subdiv=0)
    link(t, coll)
    torus("band", 0.24, 0.655, 0.045, brass_dark, coll)

    # The roof: a brass dome with a brim, and on top of it the LAMP - the one
    # light on the character, lit in the state colour.
    z = ZC + 0.70
    s = math.sqrt(1 - (0.70 / C) ** 2)
    torus("brim", z, A * s + 0.05, 0.06, brass, coll)
    bpy.ops.mesh.primitive_uv_sphere_add(segments=96, ring_count=48,
                                         location=(0, 0, z))
    dome = bpy.context.active_object
    dome.name = "dome"
    dome.scale = (A * s + 0.06, (A * s + 0.06) * B / A, 0.60)
    # Keep the top half only.
    bm = bmesh.new()
    bm.from_mesh(dome.data)
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if v.co.z < -1e-4],
                     context="VERTS")
    bm.to_mesh(dome.data)
    bm.free()
    dome.data.materials.append(brass)
    smooth(dome, subdiv=0)
    link(dome, coll)

    lamp_mat = (emissive("lamp", lamp, lamp_w) if lamp else
                principled("lamp_off", "#6E675E", rough=0.25, coat=1.0))
    uv_sphere("lamp", (0, 0, z + 0.65), (0.13, 0.13, 0.13), lamp_mat, coll)
    if lamp:
        # A halo round the lamp: Cycles has no bloom, and a lit lamp with a
        # hard edge reads as a bead. Bright at the centre, gone at the rim.
        h = bpy.data.materials.new("halo")
        h.use_nodes = True
        nt = h.node_tree
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        mix = nt.nodes.new("ShaderNodeMixShader")
        tr = nt.nodes.new("ShaderNodeBsdfTransparent")
        em = nt.nodes.new("ShaderNodeEmission")
        em.inputs["Color"].default_value = (*hex_rgb(lamp), 1.0)
        em.inputs["Strength"].default_value = lamp_w * 0.8
        lw = nt.nodes.new("ShaderNodeLayerWeight")
        lw.inputs["Blend"].default_value = 0.5
        inv = nt.nodes.new("ShaderNodeMath")
        inv.operation = "SUBTRACT"
        inv.inputs[0].default_value = 1.0
        pw = nt.nodes.new("ShaderNodeMath")
        pw.operation = "POWER"
        pw.inputs[1].default_value = 3.0
        sc = nt.nodes.new("ShaderNodeMath")
        sc.operation = "MULTIPLY"
        sc.inputs[1].default_value = 0.55
        nt.links.new(lw.outputs["Facing"], inv.inputs[1])
        nt.links.new(inv.outputs[0], pw.inputs[0])
        nt.links.new(pw.outputs[0], sc.inputs[0])
        nt.links.new(sc.outputs[0], mix.inputs[0])
        nt.links.new(tr.outputs[0], mix.inputs[1])
        nt.links.new(em.outputs[0], mix.inputs[2])
        nt.links.new(mix.outputs[0], out.inputs[0])
        uv_sphere("lamp_halo", (0, 0, z + 0.65), (0.27, 0.27, 0.27), h, coll)
    uv_sphere("lamp_cap", (0, 0, z + 0.80), (0.06, 0.06, 0.05), brass, coll)
    if lamp:
        # A real light, small, so the lamp lights the dome under it.
        d = bpy.data.lights.new("lamp_light", "POINT")
        d.energy = 6.0 * lamp_w
        d.color = hex_rgb(lamp)
        d.shadow_soft_size = 0.12
        o = bpy.data.objects.new("lamp_light", d)
        o.location = (0, -0.05, z + 0.65)
        coll.objects.link(o)


def build_face(coll, mood):
    _, _, _, eyes, mouth, brows, _, cheeks = MOODS[mood]
    ink = principled("ink", INK, rough=0.18, coat=1.0)
    shine = emissive("shine", "#FFFFFF", 3.0)
    blush = principled("blush", "#F2A48C", rough=0.6, emit="#F2A48C", emit_w=0.25)

    EX, EZ = 0.36, 1.30   # eye centres
    PEN = 0.034           # one pen weight for every drawn line

    if eyes in ("open", "look", "wide", "look_l", "look_r", "look_up", "down",
                "down_l", "down_r", "up_l", "up_r", "look_hl", "look_hr",
                "mag_l", "mag_r"):
        k = 1.22 if eyes == "wide" else 1.0
        dx = {"look": 0.05, "look_l": -0.09, "look_r": 0.09,
              "down_l": -0.065, "down_r": 0.065,
              "up_l": -0.07, "up_r": 0.07,
              "look_hl": -0.045, "look_hr": 0.045,
              "mag_l": -0.045, "mag_r": 0.035}.get(eyes, 0.0)
        dz = {"look": 0.02, "look_up": 0.085, "down": -0.08,
              "down_l": -0.08, "down_r": -0.08,
              "up_l": 0.075, "up_r": 0.075}.get(eyes, 0.0)
        for side in (-1, 1):
            x = side * EX + dx
            if eyes.startswith("mag"):   # one eye huge behind the glass
                k = 1.55 if side == 1 else 0.85
            e = uv_sphere("eye", (0, 0, 0), (0.135 * k, 0.07, 0.175 * k), ink,
                          coll)
            on_glass(e, x, EZ + dz, 0.0)
            # Two highlights, always up and to the keeper's right: one light
            # in the room, so both eyes agree about where it is.
            h1 = uv_sphere("shine", (0, 0, 0), (0.045 * k,) * 3, shine, coll, 24, 12)
            on_glass(h1, x - 0.045 * k, EZ + dz + 0.07 * k, 0.06)
            h2 = uv_sphere("shine", (0, 0, 0), (0.022 * k,) * 3, shine, coll, 24, 12)
            on_glass(h2, x + 0.05 * k, EZ + dz - 0.06 * k, 0.06)
    elif eyes == "half":          # half open: the lid has come down to the middle
        for side in (-1, 1):
            x = side * EX
            e = uv_sphere("eye", (0, 0, 0), (0.135, 0.07, 0.085), ink, coll)
            on_glass(e, x, EZ - 0.045, 0.0)
            h1 = uv_sphere("shine", (0, 0, 0), (0.03,) * 3, shine, coll, 24, 12)
            on_glass(h1, x - 0.045, EZ - 0.02, 0.06)
            stroke("lid", arc(x, EZ - 0.01, 0.15, 0.06, 15, 165), PEN, ink, coll)
    elif eyes == "content":       # the blink: closed, smiling lids
        for side in (-1, 1):
            stroke("lid", arc(side * EX, EZ + 0.02, 0.12, 0.07, 200, 340), PEN,
                   ink, coll)
    elif eyes == "happy":         # ^ ^
        for side in (-1, 1):
            stroke("lid", arc(side * EX, EZ - 0.05, 0.12, 0.10, 20, 160), PEN,
                   ink, coll)
    elif eyes == "squeeze":       # > <  screwed shut, the moment of a sneeze
        for side in (-1, 1):
            x = side * EX
            ends = [(x + side * 0.12, EZ + 0.09), (x - side * 0.07, EZ),
                    (x + side * 0.12, EZ - 0.09)]
            # A few points to each stroke, so it lies on the glass.
            pts = [(ends[j][0] + (ends[j + 1][0] - ends[j][0]) * i / 6,
                    ends[j][1] + (ends[j + 1][1] - ends[j][1]) * i / 6)
                   for j in range(2) for i in range(7)]
            stroke("lid", pts, PEN, ink, coll)
    elif eyes == "shut":          # asleep: low, level, a little heavy
        for side in (-1, 1):
            stroke("lid", arc(side * EX, EZ + 0.02, 0.12, 0.035, 195, 345), PEN,
                   ink, coll)

    MZ = 1.02
    if mouth == "none":
        pass
    elif mouth == "smile":
        stroke("mouth", arc(0, MZ + 0.06, 0.13, 0.08, 205, 335), PEN, ink, coll)
    elif mouth == "grin":
        # Open and filled: a D on its back.
        pts = arc(0, MZ + 0.05, 0.16, 0.13, 180, 360) + [(-0.16, MZ + 0.05)]
        stroke("mouth", pts, PEN, ink, coll)
        fill = uv_sphere("mouth_fill", (0, 0, 0), (0.15, 0.03, 0.065), ink, coll)
        on_glass(fill, 0, MZ - 0.005, 0.0)
    elif mouth == "flat":
        # Short, level, a hair of droop at the ends: "hm", not a dot.
        pts = [(-0.075 + 0.15 * i / 12,
                MZ + 0.012 - 0.012 * ((i - 6) / 6) ** 2 * -1) for i in range(13)]
        stroke("mouth", pts, PEN, ink, coll)
    elif mouth == "wobble":
        pts = [(-0.13 + 0.26 * i / 24,
                MZ + 0.012 * math.sin(i / 24 * 2 * math.pi * 1.5)) for i in range(25)]
        stroke("mouth", pts, PEN, ink, coll)
    elif mouth == "o":
        o = uv_sphere("mouth", (0, 0, 0), (0.075, 0.04, 0.095), ink, coll)
        on_glass(o, 0, MZ - 0.01, 0.0)

    BZ = EZ + 0.27
    if brows == "curious":       # one up, one level: "hm?"
        stroke("brow", arc(-EX, BZ + 0.02, 0.11, 0.05, 30, 150, 16), PEN * 0.9,
               ink, coll)
        stroke("brow", [(EX - 0.1, BZ - 0.02), (EX + 0.1, BZ - 0.01)], PEN * 0.9,
               ink, coll)
    elif brows == "up":          # both raised: the breath before a sneeze
        for side in (-1, 1):
            stroke("brow", arc(side * EX, BZ + 0.05, 0.11, 0.05, 25, 155, 16),
                   PEN * 0.9, ink, coll)
    elif brows in ("worried", "alarm"):
        lift = 0.05 if brows == "alarm" else 0.0
        rise = 0.16 if brows == "alarm" else 0.11
        for side in (-1, 1):
            # Inner end raised, and bowed: the worried slope. A straight
            # stroke at a shallow angle read as a dash, not an expression.
            pts = []
            for i in range(17):
                t = i / 16
                x = side * (EX + 0.12 - 0.24 * t)
                z = BZ - 0.03 + lift + rise * t * t + 0.025 * math.sin(math.pi * t)
                pts.append((x, z))
            stroke("brow", pts, PEN * 0.9, ink, coll)

    if cheeks:
        for side in (-1, 1):
            c = uv_sphere("cheek", (0, 0, 0), (0.12, 0.02, 0.06), blush, coll, 32, 16)
            on_glass(c, side * 0.60, 1.08, -0.005)


def magnifier(coll, c, grip, R):
    """A magnifying glass facing the camera: rim round c, handle to grip."""
    brass = principled("lens_brass", BRASS, metallic=1.0, rough=0.3)
    wood = principled("lens_wood", "#7A2E2A", rough=0.45, coat=0.6)
    rim = torus("lens_rim", 0, R, R * 0.13, brass, coll, sy=1.0)
    rim.location = tuple(c)
    rim.rotation_euler = (math.radians(90), 0, 0)
    # The glass: a breath of sky over what is behind it, never a cover.
    m = emissive("lens_glass", "#BFE6FF", 1.0)
    nt = m.node_tree
    mix = nt.nodes.new("ShaderNodeMixShader")
    mix.inputs[0].default_value = 0.07
    em = next(n for n in nt.nodes if n.type == "EMISSION")
    out = next(n for n in nt.nodes if n.type == "OUTPUT_MATERIAL")
    nt.links.new(nt.nodes.new("ShaderNodeBsdfTransparent").outputs[0], mix.inputs[1])
    nt.links.new(em.outputs[0], mix.inputs[2])
    nt.links.new(mix.outputs[0], out.inputs[0])
    bpy.ops.mesh.primitive_circle_add(vertices=64, radius=R, fill_type="NGON",
                                      location=tuple(c), rotation=(math.radians(90), 0, 0))
    g = bpy.context.active_object
    g.data.materials.append(m)
    link(g, coll)
    d = (grip - c).normalized()
    a, b = c + d * R, grip + d * R * 0.2
    bpy.ops.mesh.primitive_cylinder_add(vertices=24, radius=R * 0.19,
                                        depth=(b - a).length, location=tuple((a + b) / 2))
    h = bpy.context.active_object
    h.rotation_mode = "QUATERNION"
    h.rotation_quaternion = d.to_track_quat("Z", "Y")
    h.data.materials.append(wood)
    smooth(h, subdiv=0)
    link(h, coll)


def build_props(coll, mood):
    kind = PROPS.get(mood)
    if not kind:
        return
    lamp = MOODS[mood][0]
    z_lamp = ZC + 0.70 + 0.65
    if kind in ("phones", "phones_note_a", "phones_note_b"):
        # Headphones over the dome: the keeper listening to the air, which
        # is the whole of what this device does.
        pad = principled("pad", "#3B2F28", rough=0.55, coat=0.3)
        brass = principled("phones_brass", BRASS, metallic=1.0, rough=0.3)
        bpy.ops.mesh.primitive_torus_add(major_radius=1.02, minor_radius=0.045,
                                         major_segments=96, minor_segments=16,
                                         location=(0, 0.02, ZC + 0.18),
                                         rotation=(math.radians(90), 0, 0))
        band = bpy.context.active_object
        band.name = "phones_band"
        bm = bmesh.new()
        bm.from_mesh(band.data)
        bmesh.ops.delete(bm, geom=[v for v in bm.verts if v.co.y < 0.0],
                         context="VERTS")
        bm.to_mesh(band.data)
        bm.free()
        band.data.materials.append(brass)
        smooth(band, subdiv=0)
        link(band, coll)
        for side in (-1, 1):
            bpy.ops.mesh.primitive_cylinder_add(
                vertices=48, radius=0.26, depth=0.16,
                location=(side * 0.97, 0.0, ZC + 0.18),
                rotation=(0, math.radians(90), 0))
            cup = bpy.context.active_object
            cup.name = "phones_cup"
            cup.data.materials.append(pad)
            bev = cup.modifiers.new("bevel", "BEVEL")
            bev.width = 0.05
            bev.segments = 5
            smooth(cup, subdiv=0)
            link(cup, coll)
            bpy.ops.mesh.primitive_torus_add(
                major_radius=0.24, minor_radius=0.03, major_segments=48,
                minor_segments=12, location=(side * 1.05, 0.0, ZC + 0.18),
                rotation=(0, math.radians(90), 0))
            rim = bpy.context.active_object
            rim.data.materials.append(brass)
            smooth(rim, subdiv=0)
            link(rim, coll)
        if kind != "phones":
            # A note or two beside the head, so the nod has a reason.
            note = emissive("note", "#BFF3D6", 2.2)
            spots = ([(0.98, 2.30, 1.0), (0.80, 2.56, 0.7)] if kind == "phones_note_a"
                     else [(-0.98, 2.34, 1.0), (-0.78, 2.58, 0.7)])
            for (nx, nz, k) in spots:
                uv_sphere("note_head", (nx, -1.05, nz), (0.075 * k, 0.03, 0.055 * k),
                          note, coll, 24, 12)
                bpy.ops.mesh.primitive_cube_add(size=1.0)
                st = bpy.context.active_object
                st.scale = (0.014 * k, 0.01, 0.20 * k)
                st.location = (nx + 0.065 * k, -1.05, nz + 0.10 * k)
                st.data.materials.append(note)
                link(st, coll)
                bpy.ops.mesh.primitive_cube_add(size=1.0)
                fl = bpy.context.active_object
                fl.scale = (0.09 * k, 0.01, 0.022 * k)
                fl.rotation_euler = (0, math.radians(28), 0)
                fl.location = (nx + 0.10 * k, -1.05, nz + 0.17 * k)
                fl.data.materials.append(note)
                link(fl, coll)
    elif kind in BEAM_AT:
        # The lighthouse doing its job: a soft fan of light from the lamp,
        # short enough to stay inside the sprite.
        side = -1 if kind == "beam_l" else 1
        m = bpy.data.materials.new("beam")
        m.use_nodes = True
        nt = m.node_tree
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        mix = nt.nodes.new("ShaderNodeMixShader")
        tr = nt.nodes.new("ShaderNodeBsdfTransparent")
        em = nt.nodes.new("ShaderNodeEmission")
        em.inputs["Color"].default_value = (*hex_rgb(lamp), 1.0)
        em.inputs["Strength"].default_value = 3.0
        # Fade along the beam: bright at the lamp, gone at the tip.
        tc = nt.nodes.new("ShaderNodeTexCoord")
        sep = nt.nodes.new("ShaderNodeSeparateXYZ")
        ramp = nt.nodes.new("ShaderNodeValToRGB")
        ramp.color_ramp.elements[0].position = 0.0
        ramp.color_ramp.elements[0].color = (0.55, 0.55, 0.55, 1)
        ramp.color_ramp.elements[1].position = 1.0
        ramp.color_ramp.elements[1].color = (0, 0, 0, 1)
        nt.links.new(tc.outputs["Generated"], sep.inputs[0])
        nt.links.new(sep.outputs["Z"], ramp.inputs[0])
        nt.links.new(ramp.outputs["Color"], mix.inputs[0])
        nt.links.new(tr.outputs[0], mix.inputs[1])
        nt.links.new(em.outputs[0], mix.inputs[2])
        nt.links.new(mix.outputs[0], out.inputs[0])
        L = 0.95
        bpy.ops.mesh.primitive_cone_add(vertices=48, radius1=0.02, radius2=0.30,
                                        depth=L, location=(0, 0, 0))
        b = bpy.context.active_object
        b.name = "beam"
        b.data.materials.append(m)
        smooth(b, subdiv=0)
        # Point it out sideways and a little down, towards the room.
        if kind in ("beam_l", "beam_r"):
            d = Vector((side * 1.0, -0.35, -0.22)).normalized()
        else:
            # Coming round the front. Never flatter to the camera than the
            # two side frames are, so the sweep ends where they begin.
            a = math.radians(BEAM_AT[kind])
            d = Vector((math.sin(a), -max(0.35, math.cos(a)), -0.22)).normalized()
        b.rotation_mode = "QUATERNION"
        b.rotation_quaternion = d.to_track_quat("Z", "Y")
        b.location = Vector((0, 0, z_lamp)) + d * (L / 2 + 0.06)
        b.scale = (1.0, 0.45, 1.0)
        link(b, coll)
    elif kind in ("tea_up", "tea_down", "tea_mid"):
        cup_m = principled("cup", IVORY, rough=0.3, coat=0.8)
        brass = principled("cup_brass", BRASS, metallic=1.0, rough=0.3)
        tea = principled("tea", "#8A4B22", rough=0.15, coat=1.0)
        x, z = {"tea_up": (0.16, 0.92), "tea_mid": (0.37, 0.79),
                "tea_down": (0.58, 0.66)}[kind]
        y = -1.05
        R = 0.25
        bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=R, depth=0.34,
                                            location=(x, y, z))
        c = bpy.context.active_object
        c.data.materials.append(cup_m)
        smooth(c, subdiv=0)
        link(c, coll)
        torus("cup_rim", 0, R, 0.03, brass, coll, sy=1.0).location = (x, y, z + 0.17)
        bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=R - 0.03, depth=0.01,
                                            location=(x, y, z + 0.15))
        t = bpy.context.active_object
        t.data.materials.append(tea)
        link(t, coll)
        h = torus("cup_handle", 0, 0.11, 0.028, brass, coll, sy=1.0)
        h.location = (x + R + 0.06, y, z)
        h.rotation_euler = (math.radians(90), 0, 0)
        # Steam: two soft wavy wisps.
        steam = emissive("steam", "#FFF6E6", 1.6)
        for k, dx in enumerate((-0.05, 0.06)):
            pts = [(x + dx + 0.04 * math.sin(i * 0.9 + k), z + 0.24 + i * 0.05)
                   for i in range(9)]
            cu = bpy.data.curves.new("steam", "CURVE")
            cu.dimensions = "3D"
            cu.bevel_depth = 0.012
            sp = cu.splines.new("POLY")
            sp.points.add(len(pts) - 1)
            for i, (px, pz) in enumerate(pts):
                sp.points[i].co = (px, y - 0.05, pz, 1.0)
            o = bpy.data.objects.new("steam", cu)
            o.data.materials.append(steam)
            coll.objects.link(o)
    elif kind in ("book", "book_turn"):
        cover = principled("cover", "#7A2E2A", rough=0.5, coat=0.4)
        pages = principled("pages", "#FBF5E8", rough=0.7)
        ink_m = principled("book_ink", "#9A9086", rough=0.8)
        if kind == "book_turn":
            # A page on its way over, standing at the spine.
            bpy.ops.mesh.primitive_cube_add(size=1.0)
            pg = bpy.context.active_object
            pg.scale = (0.25, 0.006, 0.34)
            pg.rotation_euler = (math.radians(-30), 0, math.radians(72))
            pg.location = (0.03, -1.22, 0.69)
            pg.data.materials.append(pages)
            link(pg, coll)
        for side in (-1, 1):
            for (mat, sx, sz, th, off) in ((cover, 0.30, 0.40, 0.02, 0.0),
                                           (pages, 0.26, 0.35, 0.03, 0.025)):
                bpy.ops.mesh.primitive_cube_add(size=1.0)
                b = bpy.context.active_object
                b.scale = (sx, th, sz)
                b.rotation_euler = (math.radians(-30), 0, math.radians(side * 20))
                b.location = (side * 0.27, -1.10 - off, 0.66)
                b.data.materials.append(mat)
                link(b, coll)
            # Lines of text, so it reads as a book and not as paper.
            for k in range(5):
                bpy.ops.mesh.primitive_cube_add(size=1.0)
                ln = bpy.context.active_object
                ln.scale = (0.17, 0.005, 0.012)
                ln.rotation_euler = (math.radians(-30), 0, math.radians(side * 20))
                ln.location = (side * 0.27, -1.16, 0.77 - k * 0.055)
                ln.data.materials.append(ink_m)
                link(ln, coll)
    elif kind in ("radar_small", "radar_big", "radar_0", "radar_fade"):
        # Leaving the foot, widening, and fading as it goes.
        ring = emissive("radar", PS_GOOD, {"radar_0": 3.2, "radar_fade": 0.9}.get(kind, 2.5))
        r = {"radar_0": 0.66, "radar_small": 0.82, "radar_big": 1.02,
             "radar_fade": 1.10}[kind]
        for k, rr in enumerate((r, r - 0.22)):
            t = torus("radar", 0.12, rr, 0.018 if k else 0.026, ring, coll, sy=0.5)
    elif kind in ("confetti_1", "confetti_2", "confetti_3"):
        import random
        rnd = random.Random(int(kind[-1]))
        cols = [PS_GOOD, PS_WARN, "#F2A48C", BRASS, "#FFFFFF", "#7FB4FF"]
        mats = [emissive("conf%d" % i, c, 1.6) for i, c in enumerate(cols)]
        for i in range(26):
            x = rnd.uniform(-1.05, 1.05)
            z = rnd.uniform(0.4, 2.7)
            if abs(x) < 0.75 and 0.6 < z < 2.1:
                x = math.copysign(rnd.uniform(0.85, 1.05), x or 1)
            bpy.ops.mesh.primitive_plane_add(size=0.09, location=(x, -1.15, z))
            q = bpy.context.active_object
            q.rotation_euler = (math.radians(90 + rnd.uniform(-40, 40)),
                                rnd.uniform(0, 3), rnd.uniform(0, 3))
            q.scale = (1.0, rnd.uniform(0.4, 1.0), 1.0)
            q.data.materials.append(mats[i % len(mats)])
            link(q, coll)
    elif kind in SNORE:
        rad = SNORE[kind]
        c = Vector((0.10 + rad * 0.8, -1.02 - rad * 0.5, 1.13 - rad * 0.2))
        uv_sphere("bubble", tuple(c), (rad,) * 3, soap(), coll, 64, 32)
        uv_sphere("glint", (c.x - 0.4 * rad, c.y - 0.8 * rad, c.z + 0.42 * rad),
                  (0.2 * rad, 0.05 * rad, 0.12 * rad),
                  emissive("glint", "#FFFFFF", 3.0), coll, 16, 8)
    elif kind in BALLS:
        # Three the same, or the ring would only close every twelve frames.
        ball = principled("ball", "#5FA8FF", rough=0.3, coat=1.0, emit="#5FA8FF", emit_w=0.35)
        for b in range(3):
            a = math.radians(90 + 30 * BALLS[kind] + 120 * b)
            uv_sphere("ball", (0.70 * math.cos(a), -1.16, 1.24 + 0.62 * math.sin(a)),
                      (0.125,) * 3, ball, coll, 40, 20)
    elif kind in STARS:
        x, z = STARS[kind]
        white = emissive("star", "#EAF6FF", 4.0)
        for k in range(5):          # five points, as two crossed blades and a heart
            a = math.radians(90 + 72 * k)
            bpy.ops.mesh.primitive_cone_add(vertices=4, radius1=0.045, radius2=0.0,
                                            depth=0.17)
            c = bpy.context.active_object
            c.location = (x + 0.085 * math.cos(a), -1.0, z + 0.085 * math.sin(a))
            c.rotation_euler = (0, math.pi / 2 - a, 0)
            c.data.materials.append(white)
            link(c, coll)
        uv_sphere("star", (x, -1.0, z), (0.06,) * 3, white, coll, 24, 12)
        for k in range(7):          # the trail, back the way it came
            t = (k + 1) / 7
            tx, tz = x + 0.42 * t, z + (0.02 + 0.10 * (0.74 - x)) * t
            if tx > 0.86:
                break
            uv_sphere("trail", (tx, -0.98, tz), (0.045 * (1 - t) + 0.008,) * 3,
                      emissive("trail", "#8CC8FF", 2.6 * (1 - t) + 0.4), coll, 16, 8)
    elif kind in LENS_AT:
        (x, z), (hx, hz) = LENS_AT[kind]
        magnifier(coll, Vector((x, -1.12, z)), Vector((x + hx, -1.12, z + hz)), 0.29)
    elif kind in ("z_one", "z_two", "z_three", "question", "question_lo",
                  "question_tip", "bang", "bang_big"):
        glyphs = {"z_one": [("z", 0.55, 2.15, 0.24)],
                  "z_two": [("z", 0.55, 2.15, 0.20), ("Z", 0.80, 2.42, 0.28)],
                  # The first has drifted off; the second is going.
                  "z_three": [("Z", 0.84, 2.50, 0.24), ("z", 0.60, 2.24, 0.16)],
                  "question_lo": [("?", 0.70, 2.16, 0.28)],
                  "question_tip": [("?", 0.74, 2.30, 0.46)],
                  # Inside the sprite's edge, which cut this in half for a month.
                  "question": [("?", 0.74, 2.24, 0.42)],
                  "bang": [("!", 0.72, 2.20, 0.40)],
                  "bang_big": [("!", 0.74, 2.28, 0.54)]}[kind]
        col = PS_WARN if kind.startswith("question") else \
            PS_BAD if kind.startswith("bang") else "#E8E2D6"
        m = emissive("glyph", col, 1.4)
        for (ch, x, z, size) in glyphs:
            cu = bpy.data.curves.new("glyph", "FONT")
            cu.body = ch
            cu.size = size
            cu.extrude = 0.03
            cu.align_x = "CENTER"
            o = bpy.data.objects.new("glyph", cu)
            o.location = (x, -1.0, z)
            tip = {"question_lo": -10, "question_tip": 14, "bang_big": 8}.get(kind, 0)
            o.rotation_euler = (math.radians(90), math.radians(tip), 0)
            o.data.materials.append(m)
            coll.objects.link(o)
    elif kind == "wifi":
        brass = principled("ant", BRASS, metallic=1.0, rough=0.3)
        bpy.ops.mesh.primitive_cylinder_add(vertices=24, radius=0.025, depth=0.5,
                                            location=(0.45, 0, ZC + 0.95),
                                            rotation=(0, math.radians(25), 0))
        a = bpy.context.active_object
        a.data.materials.append(brass)
        link(a, coll)
        uv_sphere("ant_tip", (0.56, 0, ZC + 1.18), (0.06,) * 3, brass, coll)
        wave = emissive("wave", "#7FD8E8", 2.0)
        for k, r in enumerate((0.16, 0.28, 0.40)):
            cu = bpy.data.curves.new("wave", "CURVE")
            cu.dimensions = "3D"
            cu.bevel_depth = 0.022
            sp = cu.splines.new("POLY")
            pts = arc(0.56, ZC + 1.18, r, r, -50, 50, 16)
            sp.points.add(len(pts) - 1)
            for i, (px, pz) in enumerate(pts):
                sp.points[i].co = (px, -0.3, pz, 1.0)
            o = bpy.data.objects.new("wave", cu)
            o.data.materials.append(wave)
            coll.objects.link(o)
    elif kind == "dish":
        brass = principled("dish", BRASS, metallic=1.0, rough=0.25)
        bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=24,
                                             location=(0, 0, 0))
        d = bpy.context.active_object
        bm = bmesh.new()
        bm.from_mesh(d.data)
        bmesh.ops.delete(bm, geom=[v for v in bm.verts if v.co.z > -0.3],
                         context="VERTS")
        bm.to_mesh(d.data)
        bm.free()
        # Bowl opens along local +Z; point that out to the right and up,
        # towards the sky it is listening to.
        aim = Vector((1.0, -0.7, 0.6)).normalized()
        d.scale = (0.40, 0.40, 0.40)
        d.rotation_mode = "QUATERNION"
        d.rotation_quaternion = aim.to_track_quat("Z", "Y")
        d.location = Vector((0.70, -0.40, ZC + 0.72))
        d.data.materials.append(brass)
        smooth(d, subdiv=0)
        link(d, coll)
        feed = Vector((0.70, -0.40, ZC + 0.72)) + aim * 0.22
        uv_sphere("dish_feed", tuple(feed), (0.05,) * 3, brass, coll)
    elif kind == "trumpet":
        brass = principled("horn", BRASS, metallic=1.0, rough=0.25)
        bpy.ops.mesh.primitive_cone_add(vertices=48, radius1=0.05, radius2=0.30,
                                        depth=0.55, end_fill_type="NOTHING")
        h = bpy.context.active_object
        d = Vector((1.0, -0.4, 0.15)).normalized()
        h.rotation_mode = "QUATERNION"
        h.rotation_quaternion = d.to_track_quat("Z", "Y")
        h.location = Vector((0.88, -0.1, ZC + 0.05)) + d * 0.2
        h.data.materials.append(brass)
        mod = h.modifiers.new("solid", "SOLIDIFY")
        mod.thickness = 0.02
        smooth(h, subdiv=0)
        link(h, coll)
    elif kind == "orbit":
        ring = principled("orbit", BRASS, metallic=1.0, rough=0.3)
        t = torus("orbit", ZC, 1.18, 0.02, ring, coll, sy=0.35)
        t.rotation_euler = (0, math.radians(-14), 0)
        node = emissive("node", "#7FD8E8", 2.5)
        for ang in (200, 280, 340):
            a = math.radians(ang)
            x = 1.18 * math.cos(a)
            yv = 0.35 * 1.18 * math.sin(a)
            z = ZC - x * math.tan(math.radians(14))
            uv_sphere("node", (x, yv, z), (0.07,) * 3, node, coll)
    elif kind == "propeller":
        brass = principled("prop", BRASS, metallic=1.0, rough=0.3)
        blade = principled("blade", "#D8D2C8", rough=0.4, coat=0.6)
        top = ZC + 0.70 + 0.86
        bpy.ops.mesh.primitive_cylinder_add(vertices=16, radius=0.02, depth=0.14,
                                            location=(0, 0, top))
        link(bpy.context.active_object, coll).data.materials.append(brass)
        for side in (-1, 1):
            b = uv_sphere("blade", (side * 0.32, 0, top + 0.07),
                          (0.30, 0.07, 0.025), blade, coll)
            b.rotation_euler = (math.radians(side * 12), 0, 0)
    elif kind == "mortarboard":
        black = principled("board", "#2A2320", rough=0.5, coat=0.4)
        gold = principled("tassel", BRASS, metallic=1.0, rough=0.35)
        top = ZC + 0.70 + 0.56
        bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0, 0, top))
        b = bpy.context.active_object
        b.scale = (0.95, 0.95, 0.04)
        b.rotation_euler = (math.radians(8), 0, math.radians(45))
        b.data.materials.append(black)
        link(b, coll)
        cu = bpy.data.curves.new("tassel", "CURVE")
        cu.dimensions = "3D"
        cu.bevel_depth = 0.018
        sp = cu.splines.new("POLY")
        pts = [(0, -0.05, top + 0.03), (0.4, -0.35, top + 0.0),
               (0.55, -0.45, top - 0.25)]
        sp.points.add(len(pts) - 1)
        for i, p in enumerate(pts):
            sp.points[i].co = (*p, 1.0)
        o = bpy.data.objects.new("tassel", cu)
        o.data.materials.append(gold)
        coll.objects.link(o)
        uv_sphere("tassel_end", (0.55, -0.45, top - 0.30), (0.05, 0.05, 0.08),
                  gold, coll)
    elif kind == "gear":
        brass = principled("gear", BRASS, metallic=1.0, rough=0.3)
        cx, cz, y = 0.86, ZC + 0.62, -0.45
        bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=0.24, depth=0.09,
                                            location=(cx, y, cz),
                                            rotation=(math.radians(90), 0, 0))
        g = bpy.context.active_object
        g.data.materials.append(brass)
        smooth(g, subdiv=0)
        link(g, coll)
        hole = principled("hole", "#3B2F28", rough=0.5)
        bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=0.08, depth=0.1,
                                            location=(cx, y - 0.005, cz),
                                            rotation=(math.radians(90), 0, 0))
        link(bpy.context.active_object, coll).data.materials.append(hole)
        for i in range(10):
            a = math.radians(i * 36)
            bpy.ops.mesh.primitive_cube_add(size=1.0)
            t = bpy.context.active_object
            t.scale = (0.08, 0.09, 0.1)
            t.location = (cx + 0.27 * math.cos(a), y, cz + 0.27 * math.sin(a))
            t.rotation_euler = (0, -a, 0)
            t.data.materials.append(brass)
            link(t, coll)
    elif kind in ("sparkle", "sparkle_2"):
        gold = emissive("spark", "#FFE6A8", 5.0)
        # Two sets, so a star twinkles between them and does not just sit.
        for (x, z, r) in (((-0.92, 2.20, 0.20), (0.96, 2.00, 0.15),
                           (-1.00, 0.95, 0.13), (0.95, 0.80, 0.17),
                           (0.62, 2.55, 0.11)) if kind == "sparkle" else
                          ((-0.96, 2.42, 0.12), (0.98, 2.26, 0.20),
                           (-0.98, 1.20, 0.18), (0.97, 1.02, 0.11),
                           (-0.60, 2.58, 0.14))):
            # A flat four-pointed star facing the camera: long points on
            # the axes, a pinched waist between them.
            me = bpy.data.meshes.new("spark")
            verts = [(0.0, 0.0, 0.0)]
            for i in range(8):
                a = math.radians(i * 45.0)
                rr = r if i % 2 == 0 else r * 0.22
                verts.append((rr * math.sin(a), 0.0, rr * math.cos(a)))
            faces = [(0, 1 + i, 1 + (i + 1) % 8) for i in range(8)]
            me.from_pydata(verts, [], faces)
            st = bpy.data.objects.new("spark", me)
            st.location = (x, -1.1, z)
            st.data.materials.append(gold)
            coll.objects.link(st)
    elif kind in SHIP_AT:
        build_ship(coll, kind)
    elif kind in MOTH_AT:
        build_moth(coll, kind, z_lamp)
    elif kind in BUBBLES:
        build_bubbles(coll, kind)
    elif kind == "puff":
        # The sneeze itself: short strokes thrown down and out from the mouth,
        # and the jolt of it marked either side of the roof, where there is
        # dark behind them. Pale blue: white on an ivory tower is not seen.
        white = emissive("puff", "#A9DCFF", 2.2)
        # The lighthouse's roof has a wide brim, so its marks stand well
        # forward of it or the brim hides them. The lantern is as wide as
        # its sprite: there they stand further back, where nearness does
        # not magnify them off the edge, and more steeply.
        marks, my = (((28, 1.06, 1.24), (44, 1.10, 1.32), (60, 1.06, 1.24)), -0.9) \
            if STYLE == "v2" else \
            (((34, 1.04, 1.20), (50, 1.08, 1.30), (66, 1.04, 1.22)), -0.3)
        for side in (-1, 1):
            for deg, r0, r1 in marks:
                a = math.radians(deg if side > 0 else 180 - deg)
                rm = (r0 + r1) / 2
                bpy.ops.mesh.primitive_cube_add(size=1.0)
                d = bpy.context.active_object
                d.scale = (r1 - r0, 0.012, 0.026)
                d.location = (rm * math.cos(a), my, ZC + 0.10 + rm * math.sin(a))
                d.rotation_euler = (0, -a, 0)
                d.data.materials.append(white)
                link(d, coll)
        cx, cz, y = 0.0, 0.99, -1.04
        for deg, r0, r1 in ((-152, 0.17, 0.30), (-122, 0.19, 0.36),
                            (-90, 0.20, 0.33), (-58, 0.19, 0.36),
                            (-28, 0.17, 0.30)):
            a = math.radians(deg)
            rm = (r0 + r1) / 2
            bpy.ops.mesh.primitive_cube_add(size=1.0)
            d = bpy.context.active_object
            d.scale = (r1 - r0, 0.012, 0.022)
            d.location = (cx + rm * math.cos(a), y, cz + rm * math.sin(a))
            d.rotation_euler = (0, -a, 0)
            d.data.materials.append(white)
            link(d, coll)
        for deg, r in ((-138, 0.42), (-74, 0.44), (-42, 0.41)):
            a = math.radians(deg)
            uv_sphere("puff_dot", (cx + r * math.cos(a), y, cz + r * math.sin(a)),
                      (0.022,) * 3, white, coll, 16, 8)


def child(obj, root, coll):
    """Hang obj on root, keeping the place it was built at as its place
    relative to root, so a thing can be made at the origin and then put
    where it goes."""
    obj.parent = root
    return link(obj, coll)


def flat_mesh(name, verts, faces, mat, coll, thick=0.0):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    o = bpy.data.objects.new(name, me)
    o.data.materials.append(mat)
    coll.objects.link(o)
    if thick:
        sol = o.modifiers.new("solid", "SOLIDIFY")
        sol.thickness = thick
        sol.offset = 0.0
    return o


def build_ship(coll, kind):
    """A toy sailing boat on its way round the foot. Built at the origin with
    its bow along +X, then set on its circle facing the way it is going, so
    it is seen side-on in front and end-on at the sides: the turn is real."""
    th = math.radians(SHIP_AT[kind])
    k = list(SHIP_AT).index(kind)
    # Circle, height and size. The height keeps the ring of water under the
    # boat on the sprite when the boat is in front (at 0.22 the crop cut it
    # flat). The lantern's sprite ends higher and is no wider than its
    # globe, so its boat is smaller and rides higher - and no higher than
    # that, or the masthead meets the glass as the boat passes the side.
    R, z0, K = (0.96, 0.28, 1.45) if STYLE == "v2" else (0.96, 0.36, 1.15)
    root = bpy.data.objects.new("ship", None)
    coll.objects.link(root)
    root.location = (R * math.sin(th), -R * math.cos(th),
                     z0 + 0.012 * math.sin(k * 1.7))
    root.scale = (K, K, K)
    # A little roll and pitch, a different one each frame: it is on water.
    root.rotation_euler = (math.radians(5.0 * math.sin(k * 2.1)),
                           math.radians(3.0 * math.cos(k * 1.3)), th)

    wood = principled("hull", "#A8621F", rough=0.38, coat=0.6)
    deck = principled("deck", "#6E4420", rough=0.6)
    brass = principled("ship_brass", BRASS, metallic=1.0, rough=0.3)
    # Blue sails, not canvas: for half the trip the boat is in front of an
    # ivory tower, and a white sail there is a sail nobody sees.
    canvas = principled("sail", "#5FA8FF", rough=0.7, emit="#5FA8FF", emit_w=0.55)
    jib_m = principled("jib", "#9CCBFF", rough=0.7, emit="#9CCBFF", emit_w=0.55)
    blue = principled("pennant", "#FFFFFF", rough=0.5, emit="#FFFFFF", emit_w=1.0)
    foam = emissive("foam", "#CFEFFF", 1.1)

    # The hull: the lower half of a long ellipsoid, decked over.
    bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=24)
    hull = bpy.context.active_object
    hull.name = "hull"
    bm = bmesh.new()
    bm.from_mesh(hull.data)
    bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:],
                           plane_co=(0, 0, 0), plane_no=(0, 0, 1),
                           clear_outer=True)
    bmesh.ops.holes_fill(bm, edges=[e for e in bm.edges if e.is_boundary])
    bm.to_mesh(hull.data)
    bm.free()
    hull.scale = (0.27, 0.098, 0.10)
    hull.data.materials.append(wood)
    for f in hull.data.polygons:
        f.use_smooth = True
    child(hull, root, coll)
    child(uv_sphere("deck", (0, 0, 0.0), (0.245, 0.082, 0.012), deck, coll), root, coll)
    rail = torus("gunwale", 0.0, 0.265, 0.011, brass, coll, sy=0.098 / 0.27)
    child(rail, root, coll)

    bpy.ops.mesh.primitive_cylinder_add(vertices=16, radius=0.012, depth=0.44,
                                        location=(0.03, 0, 0.22))
    mast = bpy.context.active_object
    mast.data.materials.append(brass)
    child(mast, root, coll)
    # Mainsail aft of the mast, jib ahead of it, a pennant at the top. The
    # sails are let out, as they are on a boat that is going somewhere - and
    # so they still show when the boat is seen from ahead or astern.
    rig = bpy.data.objects.new("rig", None)
    coll.objects.link(rig)
    rig.parent = root
    rig.location = (0.03, 0, 0)
    rig.rotation_euler = (0, 0, math.radians(34))
    child(flat_mesh("main", [(-0.018, 0, 0.42), (-0.018, 0, 0.07), (-0.27, 0, 0.08)],
                    [(0, 1, 2)], canvas, coll, 0.008), rig, coll)
    child(flat_mesh("jib", [(0.02, 0, 0.37), (0.02, 0, 0.08), (0.22, 0, 0.05)],
                    [(0, 1, 2)], jib_m, coll, 0.008), rig, coll)
    child(flat_mesh("pennant", [(0.0, 0, 0.455), (0.0, 0, 0.40), (-0.11, 0, 0.428)],
                    [(0, 1, 2)], blue, coll, 0.006), rig, coll)
    # Water: one ring round the hull where it sits, and a wake behind it.
    ring = torus("ripple", -0.075, 0.33, 0.007, foam, coll, sy=0.42)
    child(ring, root, coll)
    for x, r in ((-0.36, 0.024), (-0.46, 0.017), (-0.54, 0.011)):
        child(uv_sphere("wake", (x, 0, -0.07), (r,) * 3, foam, coll, 16, 8), root, coll)


def build_moth(coll, kind, z_lamp):
    """A moth on its way round the lamp. Wings spread flat to the camera, so
    it reads as a moth at twenty pixels; folded on every other frame, so it
    is seen to beat them."""
    th = math.radians(MOTH_AT[kind])
    k = list(MOTH_AT).index(kind)
    spread = (k % 2 == 0)
    R, K = 0.60, 1.35
    root = bpy.data.objects.new("moth", None)
    coll.objects.link(root)
    root.location = (R * math.sin(th), -R * math.cos(th),
                     z_lamp - 0.17 + (0.035 if spread else -0.035))
    root.scale = (K, K, K)
    # Leaning into the turn.
    root.rotation_euler = (0, math.radians(-14.0 * math.sin(th)), 0)

    fur = principled("moth_body", "#C9B594", rough=0.8, emit="#C9B594", emit_w=0.35)
    wing = principled("moth_wing", "#FFF0CC", rough=0.6, emit="#FFF0CC", emit_w=0.9)
    spot = principled("moth_spot", "#E3B66A", rough=0.6, emit="#E3B66A", emit_w=0.7)
    child(uv_sphere("moth_body", (0, 0, 0), (0.034, 0.034, 0.085), fur, coll, 24, 12),
          root, coll)
    child(uv_sphere("moth_head", (0, 0, 0.09), (0.032,) * 3, fur, coll, 16, 8),
          root, coll)
    for side in (-1, 1):
        hinge = bpy.data.objects.new("hinge", None)
        coll.objects.link(hinge)
        hinge.parent = root
        # Folded: swung back about the body, which is seen as narrower.
        hinge.rotation_euler = (0, 0, math.radians(side * (10.0 if spread else 64.0)))
        up = uv_sphere("wing_up", (side * 0.125, 0, 0.055), (0.125, 0.007, 0.10),
                       wing, coll, 32, 16)
        up.rotation_euler = (0, math.radians(-side * 24), 0)
        child(up, hinge, coll)
        lo = uv_sphere("wing_lo", (side * 0.09, 0, -0.065), (0.085, 0.007, 0.075),
                       wing, coll, 32, 16)
        lo.rotation_euler = (0, math.radians(side * 18), 0)
        child(lo, hinge, coll)
        child(uv_sphere("wing_spot", (side * 0.15, -0.008, 0.065), (0.032, 0.004, 0.032),
                        spot, coll, 16, 8), hinge, coll)


def soap():
    """Soap film: a wash of blue in the middle and a full rim, blue at the
    top of it and violet at the bottom. A colour of its own, and not a
    highlight, because half the time it is in front of the keeper's ivory
    glass, where a pale bubble is a bubble nobody sees."""
    m = bpy.data.materials.new("soap")
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    mix = nt.nodes.new("ShaderNodeMixShader")
    tr = nt.nodes.new("ShaderNodeBsdfTransparent")
    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Strength"].default_value = 1.0
    lw = nt.nodes.new("ShaderNodeLayerWeight")
    lw.inputs["Blend"].default_value = 0.5
    rim = nt.nodes.new("ShaderNodeValToRGB")
    rim.color_ramp.elements[0].position = 0.42
    rim.color_ramp.elements[0].color = (0.36, 0.36, 0.36, 1)
    rim.color_ramp.elements[1].position = 0.95
    rim.color_ramp.elements[1].color = (0.96, 0.96, 0.96, 1)
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    half = nt.nodes.new("ShaderNodeMath")
    half.operation = "MULTIPLY_ADD"
    half.inputs[1].default_value = 0.5
    half.inputs[2].default_value = 0.5
    hue = nt.nodes.new("ShaderNodeValToRGB")
    hue.color_ramp.elements[0].position = 0.15
    hue.color_ramp.elements[0].color = (*hex_rgb("#8A63FF"), 1)
    hue.color_ramp.elements[1].position = 0.85
    hue.color_ramp.elements[1].color = (*hex_rgb("#2E96FF"), 1)
    nt.links.new(lw.outputs["Facing"], rim.inputs[0])
    nt.links.new(geo.outputs["Normal"], sep.inputs[0])
    nt.links.new(sep.outputs["Z"], half.inputs[0])
    nt.links.new(half.outputs[0], hue.inputs[0])
    nt.links.new(hue.outputs["Color"], em.inputs["Color"])
    nt.links.new(rim.outputs["Color"], mix.inputs[0])
    nt.links.new(tr.outputs[0], mix.inputs[1])
    nt.links.new(em.outputs[0], mix.inputs[2])
    nt.links.new(mix.outputs[0], out.inputs[0])
    return m


def build_bubbles(coll, kind):
    afloat, burst = BUBBLES[kind]
    film = soap()
    glint = emissive("glint", "#FFFFFF", 3.0)
    for age in afloat:
        x, z, r = bubble_at(age)
        y = -1.06 - 0.02 * age
        uv_sphere("bubble", (x, y, z), (r,) * 3, film, coll, 64, 32)
        # The window in it: one light in the room, up and to the left.
        g = uv_sphere("glint", (x - 0.40 * r, y - 0.80 * r, z + 0.42 * r),
                      (0.20 * r, 0.05 * r, 0.12 * r), glint, coll, 16, 8)
        g.rotation_euler = (0, math.radians(35), 0)
        uv_sphere("glint", (x + 0.42 * r, y - 0.80 * r, z - 0.40 * r),
                  (0.07 * r,) * 3, glint, coll, 16, 8)
    if burst is not None:
        x, z, r = bubble_at(burst)
        x -= 0.07   # where it would have been next, less what the sprite's edge takes
        y = -1.06 - 0.02 * burst
        spark = emissive("pop", "#E6F8FF", 2.4)
        for i in range(6):
            a = math.radians(15 + i * 60)
            bpy.ops.mesh.primitive_cube_add(size=1.0)
            d = bpy.context.active_object
            d.scale = (0.075, 0.010, 0.016)
            d.location = (x + 0.125 * math.cos(a), y, z + 0.125 * math.sin(a))
            d.rotation_euler = (0, -a, 0)
            d.data.materials.append(spark)
            link(d, coll)
        for i in range(3):
            a = math.radians(45 + i * 120)
            uv_sphere("drop", (x + 0.21 * math.cos(a), y, z + 0.21 * math.sin(a)),
                      (0.018,) * 3, spark, coll, 16, 8)



# =================================================================== v2 ===
#
# A CHIBI LIGHTHOUSE. The v1 keeper was a lantern on a stub and read as a jar.
# v2 is the whole building, cute-proportioned: a short tapered tower in ivory
# and brass stripes with a little door, a gallery with a railing, the lantern
# room as a big head (the face lives on its glass), a pointed brass roof with
# the lamp on top - and arms, which is what lets it DO things: wave, point,
# hold a cup, cheer, panic.
#
# The face is built by the v1 face code at v1 size and then scaled onto the
# smaller v2 head about its centre, so every expression carries over exactly.

# Chibi proportions: the head is the face, and the face has to read at
# 152 px tall on the glass. At 0.66 it halved the expressions; 0.82 on a
# shorter tower keeps the lighthouse and the face both.
S2 = 0.82                 # head scale relative to the v1 globe
TOWER_TOP = 0.94
ZC2 = TOWER_TOP + 0.72    # head centre height
_TF = TOWER_TOP / 1.16    # the tower's details were laid out on 1.16

# Arm poses: (right, left) as (outward degrees from hanging, forward degrees).
POSES = {
    "rest":    ((22, 8), (22, 8)),
    # Raised arms come out and FORWARD of the gallery deck - straight up,
    # they pass behind it and only the hands show.
    "wave":    ((122, 30), (22, 8)),
    "point":   ((95, 25), (22, 8)),
    "cheer":   ((118, 32), (118, 32)),
    "panic":   ((128, 35), (128, 35)),
    "hold":    ((28, 78), (28, 78)),
    "sip":     ((38, 100), (22, 8)),
    "limp":    ((10, 0), (10, 0)),
    "fidget":  ((40, 60), (40, 60)),
    # In-betweens: on the way to, or either side of, a pose above.
    "rise_1":  ((62, 16), (22, 8)),
    "rise_2":  ((98, 26), (22, 8)),
    "wave_hi": ((138, 30), (22, 8)),
    "wave_lo": ((106, 30), (22, 8)),
    "cup_lo":  ((30, 62), (22, 8)),
    "cup_mid": ((34, 82), (22, 8)),
    "crouch":  ((70, 24), (70, 24)),
    "flinch":  ((78, 24), (78, 24)),
    "fidget_b": ((46, 66), (34, 54)),
    "stretch": ((104, 12), (104, 12)),
    # Signal flags: both low, one up and one low, the other way, both up.
    # There is no arm straight out: an arm and its flag held level are wider
    # than the sprite, and what the crop cuts is the flag.
    "flag_low": ((45, 22), (45, 22)),
    "flag_ru":  ((136, 28), (45, 22)),
    "flag_lu":  ((45, 22), (136, 28)),
    "flag_up":  ((134, 30), (134, 30)),
    # The hands coming up before a sneeze, and thrown out by it.
    "ah":       ((36, 52), (36, 52)),
    "choo":     ((62, 46), (62, 46)),
    # The magnifying glass on its way up to the eye.
    "lens_lo":  ((36, 66), (22, 8)),
    "lens_mid": ((38, 92), (22, 8)),
    "lens_up":  ((40, 116), (22, 8)),
    # One arm over the other, and back.
    "alarm_ru": ((134, 35), (96, 30)),
    "alarm_lu": ((96, 30), (134, 35)),
    "dance_r":  ((112, 30), (40, 40)),
    "dance_m":  ((62, 46), (62, 46)),
    "dance_l":  ((40, 40), (112, 30)),
    "toss_r":   ((58, 62), (44, 40)),
    "toss_m":   ((50, 50), (50, 50)),
    "toss_l":   ((44, 40), (58, 62)),
}
POSE_OF = {
    "happy": "wave", "sparkle": "wave", "curious": "point", "curious_b": "point",
    "wary": "fidget", "wary_b": "fidget", "alarm": "panic", "alarm_flash": "panic",
    "sleepy": "limp", "sleepy_z1": "limp", "sleepy_z2": "limp", "wake": "limp",
    "cheer_a": "cheer", "cheer_b": "cheer", "tea_a": "sip", "tea_b": "sip",
    "read_a": "hold", "read_b": "hold", "dom_wifi": "point",
    "hello_1": "rise_1", "hello_2": "rise_2", "wave_a": "wave_hi",
    "wave_c": "wave_lo", "sparkle_b": "wave_hi",
    "wake_1": "limp", "tea_lo": "cup_lo", "tea_mid": "cup_mid",
    "tea_ahh": "cup_lo", "read_l": "hold", "read_r": "hold",
    "read_turn": "hold", "cheer_dn": "crouch", "alarm_in": "flinch",
    "alarm_mid": "panic", "wary_c": "fidget_b", "sleepy_z3": "limp",
    "yawn": "stretch",
    "sneeze_1": "ah", "sneeze_2": "choo",
    "flag_a": "flag_low", "flag_b": "flag_ru", "flag_c": "flag_lu",
    "flag_d": "flag_up",
    "cur_l": "rest", "cur_r": "rest", "cur_blink": "point",
    "cur_q1": "rise_1", "cur_q3": "wave_lo",
    "search_1": "lens_lo", "search_2": "lens_mid",
    "search_3": "lens_up", "search_4": "lens_up",
    "wary_up": "fidget_b", "wary_sh1": "ah", "wary_sh2": "fidget", "wary_blink": "ah",
    "alarm_l": "alarm_lu", "alarm_r": "alarm_ru", "alarm_ex": "flinch",
    "alarm_ex2": "crouch",
    "sleepy_out": "limp", "sleepy_nod": "limp",
    "snore_1": "limp", "snore_2": "limp", "snore_3": "limp",
    "cheer_l": "cheer", "cheer_r": "cheer",
    "dance_1": "dance_r", "dance_2": "dance_m", "dance_3": "dance_l", "dance_4": "dance_m",
    "juggle_1": "toss_r", "juggle_2": "toss_m", "juggle_3": "toss_l", "juggle_4": "toss_m",
    "juggle_1b": "toss_r", "juggle_2b": "toss_m", "juggle_3b": "toss_l",
    "juggle_4b": "toss_m", "search_2b": "lens_up", "snore_1b": "limp", "snore_2b": "limp",
    "juggle_1a": "toss_r",
    "juggle_1c": "toss_r",
    "juggle_2a": "toss_m",
    "juggle_2c": "toss_m",
    "juggle_3a": "toss_l",
    "juggle_3c": "toss_l",
    "juggle_4a": "toss_m",
    "juggle_4c": "toss_m",
    "star_1b": "rise_1", "star_2b": "rise_2",
    "star_1": "rise_1", "star_2": "rise_2", "star_3": "rise_1",
}


def tower_r(z):
    """Radius of the tapered tower at height z."""
    return 0.66 - (0.66 - 0.46) * (z / TOWER_TOP)


def build_body_v2(coll, mood):
    lamp, lamp_w, glow_w, *_ = MOODS[mood]
    tint = lamp or "#8A847C"
    urgent = lamp == PS_BAD
    inner = mix_hex("#FFD9A0", tint, 0.75 if urgent else 0.30) if lamp else None
    glass = principled("glass", mix_hex(IVORY, tint, 0.14 if urgent else 0.04)
                       if lamp else "#D8D2C8",
                       rough=0.38, sss=0.25, coat=0.6, emit=inner, emit_w=glow_w)
    brass = principled("brass", BRASS, metallic=1.0, rough=0.28)
    brass_dark = principled("brass_dark", "#9C7230", metallic=1.0, rough=0.35)
    paint = principled("paint", "#F1E8D6", rough=0.45, coat=0.3)
    stripe = principled("stripe", "#C89A48", metallic=0.6, rough=0.32, coat=0.4)
    ink = principled("door", "#3B2F28", rough=0.5, coat=0.3)

    # The tower: five stacked bands, ivory and brass, tapering upward.
    bands = [(0.00, 0.26 * _TF, paint), (0.26 * _TF, 0.42 * _TF, stripe),
             (0.42 * _TF, 0.72 * _TF, paint), (0.72 * _TF, 0.88 * _TF, stripe),
             (0.88 * _TF, TOWER_TOP, paint)]
    for z0, z1, mat in bands:
        bpy.ops.mesh.primitive_cone_add(vertices=96, radius1=tower_r(z0),
                                        radius2=tower_r(z1), depth=z1 - z0,
                                        location=(0, 0, (z0 + z1) / 2))
        t = bpy.context.active_object
        t.data.materials.append(mat)
        smooth(t, subdiv=0)
        link(t, coll)
    # A soft foot so it sits on something.
    torus("foot", 0.02, tower_r(0.02) + 0.01, 0.05, brass_dark, coll, sy=1.0)
    # The door: a dark arch at the front of the bottom band.
    zr = tower_r(0.15)
    bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=0.11, depth=0.06,
                                        location=(0, -zr + 0.01, 0.24),
                                        rotation=(math.radians(90), 0, 0))
    link(bpy.context.active_object, coll).data.materials.append(ink)
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0, -zr + 0.01, 0.12))
    dr = bpy.context.active_object
    dr.scale = (0.22, 0.06, 0.24)
    dr.data.materials.append(ink)
    link(dr, coll)
    # A little round window halfway up.
    zw = 0.57 * _TF
    bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=0.07, depth=0.05,
                                        location=(0, -tower_r(zw) + 0.01, zw),
                                        rotation=(math.radians(90), 0, 0))
    link(bpy.context.active_object, coll).data.materials.append(ink)
    t = torus("window_rim", 0, 0.075, 0.014, brass, coll, sy=1.0)
    t.location = (0, -tower_r(zw) - 0.012, zw)
    t.rotation_euler = (math.radians(90), 0, 0)

    # The gallery: a brass deck with posts and a rail - the balcony round a
    # real lighthouse's lamp room.
    bpy.ops.mesh.primitive_cylinder_add(vertices=96, radius=0.72, depth=0.07,
                                        location=(0, 0, TOWER_TOP + 0.03))
    deck = bpy.context.active_object
    deck.data.materials.append(brass)
    bev = deck.modifiers.new("bevel", "BEVEL")
    bev.width = 0.02
    bev.segments = 3
    smooth(deck, subdiv=0)
    link(deck, coll)
    rail_z = TOWER_TOP + 0.21
    torus("rail", rail_z, 0.70, 0.018, brass, coll, sy=1.0)
    for i in range(18):
        a = math.radians(i * 20.0)
        bpy.ops.mesh.primitive_cylinder_add(
            vertices=12, radius=0.014, depth=0.18,
            location=(0.70 * math.cos(a), 0.70 * math.sin(a), TOWER_TOP + 0.12))
        link(bpy.context.active_object, coll).data.materials.append(brass)

    # The lantern room - the head.
    uv_sphere("glass", (0, 0, ZC2), (A * S2, B * S2, C * S2), glass, coll,
              seg=96, rings=48)

    # The roof: a pointed brass cap with a brim.
    z_roof = ZC2 + 0.58
    torus("brim", z_roof, 0.64, 0.05, brass, coll, sy=1.0)
    bpy.ops.mesh.primitive_cone_add(vertices=96, radius1=0.66, radius2=0.05,
                                    depth=0.46, location=(0, 0, z_roof + 0.23))
    roof = bpy.context.active_object
    roof.data.materials.append(brass)
    smooth(roof, subdiv=1)
    link(roof, coll)

    zl = z_roof + 0.58
    lamp_mat = (emissive("lamp", lamp, lamp_w) if lamp else
                principled("lamp_off", "#6E675E", rough=0.25, coat=1.0))
    uv_sphere("lamp", (0, 0, zl), (0.11, 0.11, 0.11), lamp_mat, coll)
    if lamp:
        h = bpy.data.materials.new("halo")
        h.use_nodes = True
        nt = h.node_tree
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        mix = nt.nodes.new("ShaderNodeMixShader")
        tr = nt.nodes.new("ShaderNodeBsdfTransparent")
        em = nt.nodes.new("ShaderNodeEmission")
        em.inputs["Color"].default_value = (*hex_rgb(lamp), 1.0)
        em.inputs["Strength"].default_value = lamp_w * 0.8
        lw = nt.nodes.new("ShaderNodeLayerWeight")
        lw.inputs["Blend"].default_value = 0.5
        inv = nt.nodes.new("ShaderNodeMath")
        inv.operation = "SUBTRACT"
        inv.inputs[0].default_value = 1.0
        pw = nt.nodes.new("ShaderNodeMath")
        pw.operation = "POWER"
        pw.inputs[1].default_value = 3.0
        scn = nt.nodes.new("ShaderNodeMath")
        scn.operation = "MULTIPLY"
        scn.inputs[1].default_value = 0.55
        nt.links.new(lw.outputs["Facing"], inv.inputs[1])
        nt.links.new(inv.outputs[0], pw.inputs[0])
        nt.links.new(pw.outputs[0], scn.inputs[0])
        nt.links.new(scn.outputs[0], mix.inputs[0])
        nt.links.new(tr.outputs[0], mix.inputs[1])
        nt.links.new(em.outputs[0], mix.inputs[2])
        nt.links.new(mix.outputs[0], out.inputs[0])
        uv_sphere("lamp_halo", (0, 0, zl), (0.24, 0.24, 0.24), h, coll)
        d = bpy.data.lights.new("lamp_light", "POINT")
        d.energy = 6.0 * lamp_w
        d.color = hex_rgb(lamp)
        d.shadow_soft_size = 0.1
        o = bpy.data.objects.new("lamp_light", d)
        o.location = (0, -0.05, zl)
        coll.objects.link(o)
    uv_sphere("lamp_cap", (0, 0, zl + 0.13), (0.05, 0.05, 0.045), brass, coll)


def build_face_v2(coll, mood):
    """The v1 face, built at v1 size, then scaled onto the v2 head."""
    tmp = bpy.data.collections.new("face_tmp")
    bpy.context.scene.collection.children.link(tmp)
    build_face(tmp, mood)
    # The lantern's window frames: brass mullions either side of the face,
    # drawn on the glass with the same pen as the face so they wrap it.
    brass = principled("mullion", BRASS, metallic=1.0, rough=0.3)
    for side in (-1, 1):
        pts = [(side * 0.86, ZC + (i - 8) * 0.06) for i in range(17)]
        stroke("mullion", pts, 0.016, brass, tmp, lift=0.01)
    _onto_head(tmp, coll)


def _onto_head(tmp, coll):
    """Move everything in tmp, built about the v1 globe, onto the v2 head."""
    piv = bpy.data.objects.new("head_pivot", None)
    piv.location = (0, 0, ZC)
    tmp.objects.link(piv)
    bpy.context.view_layer.update()
    for o in list(tmp.objects):
        if o is piv or o.parent is not None:
            continue
        mw = o.matrix_world.copy()
        o.parent = piv
        o.matrix_parent_inverse = piv.matrix_world.inverted()
        o.matrix_world = mw
    piv.location = (0, 0, ZC2)
    piv.scale = (S2, S2, S2)
    for o in list(tmp.objects):
        tmp.objects.unlink(o)
        coll.objects.link(o)
    bpy.data.collections.remove(tmp)


# Where each prop belongs on the lighthouse.
HEAD_PROPS = {"phones", "phones_note_a", "phones_note_b", "beam_l", "beam_r",
              "beam_fl", "beam_f", "beam_fr", "sparkle", "sparkle_2",
              "z_one", "z_two", "z_three",
              "question", "question_lo", "question_tip", "bang", "bang_big", "wifi", "dish", "trumpet", "orbit", "propeller",
              "mortarboard", "gear", "puff",
              "beam_l2", "beam_fl2", "beam_fr2", "beam_r2"} | set(MOTH_AT) | set(BUBBLES) \
             | set(SNORE) | set(BALLS) | set(STARS)
FOOT_PROPS = {"radar_small", "radar_big", "radar_0", "radar_fade",
              "confetti_1", "confetti_2", "confetti_3"} | set(SHIP_AT)


def build_props_v2(coll, mood):
    kind = PROPS.get(mood)
    if not kind:
        return
    if kind in FOOT_PROPS:
        build_props(coll, mood)
        return
    if kind in HEAD_PROPS:
        tmp = bpy.data.collections.new("prop_tmp")
        bpy.context.scene.collection.children.link(tmp)
        build_props(tmp, mood)
        _onto_head(tmp, coll)
        return
    # Held props.
    if kind in LENS_AT:
        # Where the globe's lens would be on this head, held by the hand.
        (x, z), _ = LENS_AT[kind]
        h = HANDS[1]
        magnifier(coll, Vector((x * S2, -1.06, ZC2 + (z - ZC) * S2)),
                  Vector((h.x, min(h.y, -0.80) - 0.10, h.z)), 0.29 * S2)
        return
    if kind in ("tea_up", "tea_down", "tea_mid"):
        h = HANDS.get(1)
        cup_m = principled("cup", IVORY, rough=0.3, coat=0.8)
        brass = principled("cup_brass", BRASS, metallic=1.0, rough=0.3)
        tea = principled("tea", "#8A4B22", rough=0.15, coat=1.0)
        R, D = 0.15, 0.20
        c = h + Vector((-0.06, -0.10, 0.10))
        bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=R, depth=D,
                                            location=tuple(c))
        o = bpy.context.active_object
        o.data.materials.append(cup_m)
        smooth(o, subdiv=0)
        link(o, coll)
        torus("cup_rim", 0, R, 0.02, brass, coll, sy=1.0).location = tuple(c + Vector((0, 0, D / 2)))
        bpy.ops.mesh.primitive_cylinder_add(vertices=48, radius=R - 0.02, depth=0.01,
                                            location=tuple(c + Vector((0, 0, D / 2 - 0.02))))
        o = bpy.context.active_object
        o.data.materials.append(tea)
        link(o, coll)
        steam = emissive("steam", "#FFF6E6", 1.6)
        for k, dx in enumerate((-0.04, 0.05)):
            pts = [(c.x + dx + 0.03 * math.sin(i * 0.9 + k), c.z + D / 2 + 0.06 + i * 0.04)
                   for i in range(8)]
            cu = bpy.data.curves.new("steam", "CURVE")
            cu.dimensions = "3D"
            cu.bevel_depth = 0.01
            sp = cu.splines.new("POLY")
            sp.points.add(len(pts) - 1)
            for i, (px, pz) in enumerate(pts):
                sp.points[i].co = (px, c.y - 0.03, pz, 1.0)
            so = bpy.data.objects.new("steam", cu)
            so.data.materials.append(steam)
            coll.objects.link(so)
    elif kind in ("book", "book_turn"):
        a, b = HANDS.get(1), HANDS.get(-1)
        mid = (a + b) / 2 + Vector((0, -0.10, 0.12))
        cover = principled("cover", "#7A2E2A", rough=0.5, coat=0.4)
        pages = principled("pages", "#FBF5E8", rough=0.7)
        ink_m = principled("book_ink", "#9A9086", rough=0.8)
        if kind == "book_turn":
            bpy.ops.mesh.primitive_cube_add(size=1.0)
            pg = bpy.context.active_object
            pg.scale = (0.18, 0.005, 0.25)
            pg.rotation_euler = (math.radians(-30), 0, math.radians(72))
            pg.location = tuple(mid + Vector((0.02, -0.07, 0.02)))
            pg.data.materials.append(pages)
            link(pg, coll)
        for side in (-1, 1):
            for (mat, sx, sz, th, off) in ((cover, 0.22, 0.30, 0.02, 0.0),
                                           (pages, 0.19, 0.26, 0.03, 0.02)):
                bpy.ops.mesh.primitive_cube_add(size=1.0)
                bk = bpy.context.active_object
                bk.scale = (sx, th, sz)
                bk.rotation_euler = (math.radians(-30), 0, math.radians(side * 20))
                bk.location = tuple(mid + Vector((side * 0.11, -off, 0)))
                bk.data.materials.append(mat)
                link(bk, coll)
            for k in range(4):
                bpy.ops.mesh.primitive_cube_add(size=1.0)
                ln = bpy.context.active_object
                ln.scale = (0.12, 0.005, 0.01)
                ln.rotation_euler = (math.radians(-30), 0, math.radians(side * 20))
                ln.location = tuple(mid + Vector((side * 0.11, -0.05, 0.08 - k * 0.045)))
                ln.data.materials.append(ink_m)
                link(ln, coll)


    elif kind.startswith("flag_"):
        # A flag in each hand: the pole carries the arm on, and the cloth is
        # two triangles, sky blue and white, hanging from its outer half.
        # The pole's tip is the widest thing in the picture and has to stay
        # inside the sprite's crop (tools/avatar/to_lvgl.py takes that from
        # the keeper alone), which is what sets its length. The cloth hangs
        # straight down for the same reason: square to the pole it would
        # reach further out than the tip does.
        pole_m = principled("flag_pole", BRASS, metallic=1.0, rough=0.3)
        cloth = (principled("flag_blue", "#5FA8FF", rough=0.6, emit="#5FA8FF", emit_w=0.55),
                 principled("flag_white", "#FFFFFF", rough=0.6, emit="#FFFFFF", emit_w=0.35))
        down = Vector((0, 0, -1))
        for side in (1, -1):
            h, d = HANDS[side], ARMS[side]
            L = 0.46
            bpy.ops.mesh.primitive_cylinder_add(vertices=16, radius=0.016, depth=L,
                                                location=h + d * (L / 2 - 0.05))
            pole = bpy.context.active_object
            pole.rotation_mode = "QUATERNION"
            pole.rotation_quaternion = d.to_track_quat("Z", "Y")
            pole.data.materials.append(pole_m)
            link(pole, coll)
            uv_sphere("pole_tip", tuple(h + d * (L - 0.05)), (0.026,) * 3, pole_m,
                      coll, 16, 8)
            # Up a pole that is nearly upright there is no "down" left to
            # hang by, so there the cloth flies outwards.
            hang = down
            if abs(d.dot(down)) > 0.90:
                out = Vector((side, 0, 0))
                hang = (out - d * d.dot(out)).normalized()
            a, b = h + d * 0.13, h + d * 0.40
            c, e = b + hang * 0.30, a + hang * 0.30
            quad = [tuple(v + Vector((0, -0.02, 0))) for v in (a, b, c, e)]
            flat_mesh("flag", quad, [(0, 1, 2)], cloth[0], coll, 0.008)
            flat_mesh("flag", quad, [(0, 2, 3)], cloth[1], coll, 0.008)


HANDS = {}   # side -> hand centre, filled by build_arms_v2 for hand props
ARMS = {}    # side -> the way the arm points, shoulder to hand


def build_arms_v2(coll, mood):
    from mathutils import Euler
    pose = POSES[POSE_OF.get(mood, "rest")]
    skin = principled("arm", "#F1E8D6", rough=0.45, coat=0.3)
    cuff = principled("cuff", BRASS, metallic=1.0, rough=0.3)
    L = 0.46
    for side, (out_deg, fwd_deg) in zip((1, -1), pose):
        zs = TOWER_TOP - 0.20   # below the deck, or the deck hides the arm
        sh = Vector((side * (tower_r(zs) - 0.03), -0.04, zs))
        rot = Euler((math.radians(-fwd_deg), math.radians(-side * out_deg), 0),
                    "XYZ").to_matrix()
        tip = sh + rot @ Vector((0, 0, -L))
        mid = (sh + tip) / 2
        d = (tip - sh).normalized()
        bpy.ops.mesh.primitive_cylinder_add(vertices=24, radius=0.088,
                                            depth=L, location=mid)
        arm = bpy.context.active_object
        arm.rotation_mode = "QUATERNION"
        arm.rotation_quaternion = d.to_track_quat("Z", "Y")
        arm.data.materials.append(skin)
        smooth(arm, subdiv=0)
        link(arm, coll)
        uv_sphere("shoulder", tuple(sh), (0.098,) * 3, skin, coll, 24, 12)
        HANDS[side] = tip + d * 0.03
        ARMS[side] = d
        uv_sphere("hand", tuple(HANDS[side]), (0.12,) * 3, skin, coll, 32, 16)
        t = torus("cuff", 0, 0.092, 0.022, cuff, coll, sy=1.0)
        t.location = tuple(tip - d * 0.06)
        t.rotation_mode = "QUATERNION"
        t.rotation_quaternion = d.to_track_quat("Z", "Y")


def render_v2(mood, path):
    sc = bpy.context.scene
    coll = bpy.data.collections.new("keeper_" + mood)
    sc.collection.children.link(coll)
    build_body_v2(coll, mood)
    build_face_v2(coll, mood)
    build_arms_v2(coll, mood)
    build_props_v2(coll, mood)
    tilt = MOODS[mood][6]
    squash = XFORM.get(mood)
    if tilt or squash:
        piv = bpy.data.objects.new("pivot", None)
        coll.objects.link(piv)
        for o in list(coll.objects):
            if o is not piv and o.parent is None:
                o.parent = piv
        piv.rotation_euler = (0, math.radians(tilt), 0)
        if squash:
            piv.scale = (squash[0], squash[0], squash[1])
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    return coll


def render(mood, path):
    if STYLE == "v2":
        return render_v2(mood, path)
    sc = bpy.context.scene
    coll = bpy.data.collections.new("keeper_" + mood)
    sc.collection.children.link(coll)
    build_body(coll, mood)
    build_face(coll, mood)
    build_props(coll, mood)
    tilt = MOODS[mood][6]
    squash = XFORM.get(mood)
    if tilt or squash:
        # Lean, or squash, the whole keeper from its foot.
        piv = bpy.data.objects.new("pivot", None)
        coll.objects.link(piv)
        for o in list(coll.objects):
            if o is not piv and o.parent is None:
                o.parent = piv
        piv.rotation_euler = (0, math.radians(tilt), 0)
        if squash:
            piv.scale = (squash[0], squash[0], squash[1])
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    return coll


def setup_render():
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    try:
        prefs = bpy.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "METAL"
        prefs.get_devices()
        for d in prefs.devices:
            d.use = True
        sc.cycles.device = "GPU"
    except Exception as e:  # noqa: BLE001 - CPU is a fine fallback
        print("keeper: GPU unavailable (%s), rendering on CPU" % e)
    sc.cycles.samples = SAMPLES
    sc.cycles.use_denoising = True
    sc.render.resolution_x = RES
    sc.render.resolution_y = RES
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"
    # Standard, not AgX/Filmic: the lamp has to come out in the state colour
    # the rest of the face uses, not a tone-mapped cousin of it.
    sc.view_settings.view_transform = "Standard"
    sc.view_settings.look = "None"


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    moods = argv or list(MOODS)
    if STYLE == "v1":
        moods = [m for m in moods if m not in V2_ONLY]
    os.makedirs(OUT_DIR, exist_ok=True)
    reset()
    setup_render()
    build_world()
    build_lights()
    build_camera()
    for mood in moods:
        coll = render(mood, os.path.join(OUT_DIR, mood + ".png"))
        print("keeper: rendered", mood)
        # One keeper in the scene at a time.
        for o in list(coll.all_objects):
            bpy.data.objects.remove(o, do_unlink=True)
        bpy.data.collections.remove(coll)
    if os.environ.get("KEEPER_NO_BLEND") == "1":
        return
    # The saved .blend opens on the calm keeper, ready to orbit and render.
    coll = bpy.data.collections.new("keeper_calm")
    bpy.context.scene.collection.children.link(coll)
    if STYLE == "v2":
        build_body_v2(coll, "calm")
        build_face_v2(coll, "calm")
        build_arms_v2(coll, "calm")
    else:
        build_body(coll, "calm")
        build_face(coll, "calm")
    bpy.context.scene.render.filepath = os.path.join(OUT_DIR, "")
    bpy.ops.wm.save_as_mainfile(filepath=BLEND, compress=True)
    print("keeper: saved", BLEND)

main()
