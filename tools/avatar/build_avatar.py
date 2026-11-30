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
OUT_DIR = os.path.join(ROOT, "assets", "avatar", "render")
BLEND = os.path.join(ROOT, "assets", "avatar", "pharos_keeper.blend")

RES = 768
SAMPLES = 96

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
# eyes:  open | look | wide | content (closed, smiling) | happy (^ ^) | shut
# mouth: smile | grin | flat | wobble | o
# brows: none | curious | worried | alarm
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
    "curious_b": (PS_WARN, 2.4,   0.14,     "look",    "flat",   "curious", 5.0, True),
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
    target = Vector((0, 0, 1.36))
    o.location = target + Vector((0, -6.4, 1.05))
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

    if eyes in ("open", "look", "wide", "look_l", "look_r", "down"):
        k = 1.22 if eyes == "wide" else 1.0
        dx = {"look": 0.05, "look_l": -0.09, "look_r": 0.09}.get(eyes, 0.0)
        dz = {"look": 0.02, "down": -0.08}.get(eyes, 0.0)
        for side in (-1, 1):
            x = side * EX + dx
            e = uv_sphere("eye", (0, 0, 0), (0.135 * k, 0.07, 0.175 * k), ink,
                          coll)
            on_glass(e, x, EZ + dz, 0.0)
            # Two highlights, always up and to the keeper's right: one light
            # in the room, so both eyes agree about where it is.
            h1 = uv_sphere("shine", (0, 0, 0), (0.045 * k,) * 3, shine, coll, 24, 12)
            on_glass(h1, x - 0.045 * k, EZ + dz + 0.07 * k, 0.06)
            h2 = uv_sphere("shine", (0, 0, 0), (0.022 * k,) * 3, shine, coll, 24, 12)
            on_glass(h2, x + 0.05 * k, EZ + dz - 0.06 * k, 0.06)
    elif eyes == "content":       # the blink: closed, smiling lids
        for side in (-1, 1):
            stroke("lid", arc(side * EX, EZ + 0.02, 0.12, 0.07, 200, 340), PEN,
                   ink, coll)
    elif eyes == "happy":         # ^ ^
        for side in (-1, 1):
            stroke("lid", arc(side * EX, EZ - 0.05, 0.12, 0.10, 20, 160), PEN,
                   ink, coll)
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


def build_props(coll, mood):
    kind = PROPS.get(mood)
    if not kind:
        return
    lamp = MOODS[mood][0]
    z_lamp = ZC + 0.70 + 0.65
    if kind == "phones":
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
    elif kind in ("beam_l", "beam_r"):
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
        d = Vector((side * 1.0, -0.35, -0.22)).normalized()
        b.rotation_mode = "QUATERNION"
        b.rotation_quaternion = d.to_track_quat("Z", "Y")
        b.location = Vector((0, 0, z_lamp)) + d * (L / 2 + 0.06)
        b.scale = (1.0, 0.45, 1.0)
        link(b, coll)
    elif kind in ("tea_up", "tea_down"):
        cup_m = principled("cup", IVORY, rough=0.3, coat=0.8)
        brass = principled("cup_brass", BRASS, metallic=1.0, rough=0.3)
        tea = principled("tea", "#8A4B22", rough=0.15, coat=1.0)
        up = kind == "tea_up"
        x, z = (0.16, 0.92) if up else (0.58, 0.66)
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
    elif kind == "book":
        cover = principled("cover", "#7A2E2A", rough=0.5, coat=0.4)
        pages = principled("pages", "#FBF5E8", rough=0.7)
        ink_m = principled("book_ink", "#9A9086", rough=0.8)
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
    elif kind in ("radar_small", "radar_big"):
        ring = emissive("radar", PS_GOOD, 2.5)
        r = 0.82 if kind == "radar_small" else 1.02
        for k, rr in enumerate((r, r - 0.22)):
            t = torus("radar", 0.12, rr, 0.018 if k else 0.026, ring, coll, sy=0.5)
    elif kind in ("confetti_1", "confetti_2"):
        import random
        rnd = random.Random(1 if kind == "confetti_1" else 2)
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
    elif kind in ("z_one", "z_two", "question"):
        glyphs = {"z_one": [("z", 0.55, 2.15, 0.24)],
                  "z_two": [("z", 0.55, 2.15, 0.20), ("Z", 0.80, 2.42, 0.28)],
                  "question": [("?", 0.92, 2.25, 0.5)]}[kind]
        col = "#E8E2D6" if kind != "question" else PS_WARN
        m = emissive("glyph", col, 1.4)
        for (ch, x, z, size) in glyphs:
            cu = bpy.data.curves.new("glyph", "FONT")
            cu.body = ch
            cu.size = size
            cu.extrude = 0.03
            cu.align_x = "CENTER"
            o = bpy.data.objects.new("glyph", cu)
            o.location = (x, -1.0, z)
            o.rotation_euler = (math.radians(90), 0, 0)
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
    elif kind == "sparkle":
        gold = emissive("spark", "#FFE6A8", 5.0)
        for (x, z, r) in ((-0.92, 2.20, 0.20), (0.96, 2.00, 0.15),
                          (-1.00, 0.95, 0.13), (0.95, 0.80, 0.17),
                          (0.62, 2.55, 0.11)):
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


def render(mood, path):
    sc = bpy.context.scene
    coll = bpy.data.collections.new("keeper_" + mood)
    sc.collection.children.link(coll)
    build_body(coll, mood)
    build_face(coll, mood)
    build_props(coll, mood)
    tilt = MOODS[mood][6]
    if tilt:
        # Lean the whole keeper from its foot.
        piv = bpy.data.objects.new("pivot", None)
        coll.objects.link(piv)
        for o in list(coll.objects):
            if o is not piv and o.parent is None:
                o.parent = piv
        piv.rotation_euler = (0, math.radians(tilt), 0)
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
    # The saved .blend opens on the calm keeper, ready to orbit and render.
    coll = bpy.data.collections.new("keeper_calm")
    bpy.context.scene.collection.children.link(coll)
    build_body(coll, "calm")
    build_face(coll, "calm")
    bpy.context.scene.render.filepath = os.path.join(OUT_DIR, "")
    bpy.ops.wm.save_as_mainfile(filepath=BLEND, compress=True)
    print("keeper: saved", BLEND)

main()
