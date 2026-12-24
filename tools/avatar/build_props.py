#!/usr/bin/env python3
"""The things the keeper finds, modelled in Blender in the keeper's own style.

    /Applications/Blender.app/Contents/MacOS/Blender -b -P tools/avatar/build_props.py -- [prop ...]

Renders assets/avatar/props/<prop>.png (RGBA, transparent) for every prop in
PROPS, then saves assets/avatar/pharos_props.blend with all of them laid out
in a row, ready to orbit. props_to_lvgl.py turns the renders into the LVGL
images the item card shows at the keeper's side.

STYLE. Same studio as build_avatar.py: the same HDR, the same warm key and
the strong rims that keep an object from floating in nothing on a true-black
AMOLED. Chunky, matte, bevelled, few colours - graphite bodies, the house
brass for rings and clips, dark coated glass for every lens, and one small
emissive light per device, because a camera's recording LED is the honest
tell of what it is. Nothing is a brand's logo or trade dress: a body camera
is the shape of a body camera, not any company's.
"""
import math
import os
import sys

import bpy
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
OUT_DIR = os.path.join(ROOT, "assets", "avatar", "props")
BLEND = os.path.join(ROOT, "assets", "avatar", "pharos_props.blend")

RES = 640
SAMPLES = 72

# ---------------------------------------------------------------- palette --
def hex_rgb(h):
    h = h.lstrip("#")
    srgb = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    return tuple(c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
                 for c in srgb)


PS_GOOD = "#39DB84"
PS_WARN = "#FFC34A"
PS_BAD = "#E75142"
IVORY = "#F4EBD8"
BRASS = "#C9973F"
GRAPHITE = "#34343B"   # device bodies
SOOT = "#1C1C21"       # the darker plastic
GLASS = "#141C2C"      # lens glass, coated
ORANGE = "#F07A2C"     # the handheld's shell
BOARD = "#1F5A3A"      # a circuit board


# ------------------------------------------------------------- materials ---
def principled(name, base, metallic=0.0, rough=0.5, emit=None, emit_w=0.0,
               coat=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    p = m.node_tree.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*hex_rgb(base), 1.0)
    p.inputs["Metallic"].default_value = metallic
    p.inputs["Roughness"].default_value = rough
    if coat:
        p.inputs["Coat Weight"].default_value = coat
        p.inputs["Coat Roughness"].default_value = 0.06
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


class Mats:
    def __init__(self):
        self.graphite = principled("graphite", GRAPHITE, rough=0.45)
        self.soot = principled("soot", SOOT, rough=0.55)
        self.ivory = principled("ivory", IVORY, rough=0.35, coat=0.5)
        self.brass = principled("brass", BRASS, metallic=1.0, rough=0.28)
        self.glass = principled("glass", GLASS, rough=0.05, coat=1.0)
        self.orange = principled("orange", ORANGE, rough=0.4, coat=0.3)
        self.board = principled("board", BOARD, rough=0.5)
        self.screen = principled("screen", "#0E1A2A", rough=0.1, coat=1.0,
                                 emit="#2B4A7A", emit_w=0.6)
        self.paper = principled("paper", "#EDE8DC", rough=0.8)
        self.ink = principled("ink", "#2A2A2A", rough=0.8)
        self.led_red = emissive("led_red", PS_BAD, 14.0)
        self.led_green = emissive("led_green", PS_GOOD, 10.0)
        self.led_white = emissive("led_white", "#FFF3E0", 12.0)
        self.wave_red = emissive("wave_red", PS_BAD, 5.0)
        self.wave_gold = emissive("wave_gold", PS_WARN, 4.5)
        self.red = principled("red", PS_BAD, rough=0.35, coat=0.6)
        self.yellow = principled("yellow", PS_WARN, rough=0.4, coat=0.5)
        self.steel = principled("steel", "#B9BEC6", metallic=1.0, rough=0.3)


# ------------------------------------------------------------- primitives --
def _finish(o, name, mat, coll, bevel=0.0, smooth_shade=True):
    o.name = name
    if mat is not None:
        o.data.materials.append(mat)
    if bevel:
        b = o.modifiers.new("bev", "BEVEL")
        b.width = bevel
        b.segments = 4
        b.limit_method = "ANGLE"
    if smooth_shade:
        for f in o.data.polygons:
            f.use_smooth = True
        if bevel:
            # Smooth the bevel, keep the flat faces crisp.
            try:
                bpy.ops.object.shade_auto_smooth()
            except Exception:  # noqa: BLE001 - older Blender: fine without
                pass
    for c in o.users_collection:
        c.objects.unlink(o)
    coll.objects.link(o)
    return o


def box(name, loc, scale, mat, coll, rot=(0, 0, 0), bevel=0.03):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=loc)
    o = bpy.context.active_object
    o.scale = scale
    o.rotation_euler = [math.radians(a) for a in rot]
    return _finish(o, name, mat, coll, bevel)


def cyl(name, loc, r, depth, mat, coll, rot=(0, 0, 0), verts=64, bevel=0.0):
    bpy.ops.mesh.primitive_cylinder_add(vertices=verts, radius=r, depth=depth,
                                        location=loc)
    o = bpy.context.active_object
    o.rotation_euler = [math.radians(a) for a in rot]
    return _finish(o, name, mat, coll, bevel)


def sphere(name, loc, r, mat, coll, scale=(1, 1, 1)):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=24,
                                         radius=r, location=loc)
    o = bpy.context.active_object
    o.scale = scale
    return _finish(o, name, mat, coll)


def ring(name, loc, major, minor, mat, coll, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_torus_add(major_radius=major, minor_radius=minor,
                                     major_segments=96, minor_segments=24,
                                     location=loc)
    o = bpy.context.active_object
    o.rotation_euler = [math.radians(a) for a in rot]
    return _finish(o, name, mat, coll)


def arc(name, centre, radius, a0, a1, width, mat, coll, plane="xz"):
    """An emissive arc: radio waves, the one bit of drawing the props do."""
    pts = []
    n = 24
    for i in range(n + 1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        if plane == "xz":
            pts.append((centre[0] + radius * math.cos(a), centre[1],
                        centre[2] + radius * math.sin(a)))
        else:
            pts.append((centre[0] + radius * math.cos(a),
                        centre[1] + radius * math.sin(a), centre[2]))
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions = "3D"
    cu.bevel_depth = width
    cu.bevel_resolution = 6
    cu.use_fill_caps = True
    sp = cu.splines.new("POLY")
    sp.points.add(len(pts) - 1)
    for i, p in enumerate(pts):
        sp.points[i].co = (*p, 1.0)
    o = bpy.data.objects.new(name, cu)
    o.data.materials.append(mat)
    coll.objects.link(o)
    return o


def cone(name, loc, r, depth, mat, coll, rot=(0, 0, 0), verts=32):
    bpy.ops.mesh.primitive_cone_add(vertices=verts, radius1=r, radius2=0.0,
                                    depth=depth, location=loc)
    o = bpy.context.active_object
    o.rotation_euler = [math.radians(a) for a in rot]
    return _finish(o, name, mat, coll)


def wire(name, pts, width, mat, coll):
    """A bevelled 3D polyline: a rod, a fishing line, a hook, a zigzag."""
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions = "3D"
    cu.bevel_depth = width
    cu.bevel_resolution = 6
    cu.use_fill_caps = True
    sp = cu.splines.new("POLY")
    sp.points.add(len(pts) - 1)
    for i, pt in enumerate(pts):
        sp.points[i].co = (*pt, 1.0)
    o = bpy.data.objects.new(name, cu)
    o.data.materials.append(mat)
    coll.objects.link(o)
    return o


def plate(name, loc, outline, depth, mat, coll, rot=(0, 0, 0), bevel=0.03):
    """A flat shape cut from sheet: `outline` is (x, z) points, anticlockwise
    as the camera sees them, given `depth` front to back. For the few things
    a box or a disc cannot be - a shield, a pointer."""
    n = len(outline)
    verts = ([(x, -depth / 2, z) for x, z in outline] +
             [(x, depth / 2, z) for x, z in outline])
    faces = [tuple(range(n)), tuple(range(2 * n - 1, n - 1, -1))]
    for i in range(n):
        j = (i + 1) % n
        faces.append((i, i + n, j + n, j))
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.update()
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    # Active and alone in the selection, as a primitive_*_add leaves its
    # object: _finish's auto-smooth works on the selection.
    for s in list(bpy.context.selected_objects):
        s.select_set(False)
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    o.location = loc
    o.rotation_euler = [math.radians(a) for a in rot]
    return _finish(o, name, mat, coll, bevel)


def router(m, c, at, body, led, antennas=True):
    """The little access point several of the attack props are built round:
    a flat box, two antennas, one light."""
    x, y, z = at
    box("ap_body", (x, y, z), (1.15, 0.72, 0.34), body, c, bevel=0.07)
    box("ap_lid", (x, y, z + 0.18), (0.95, 0.56, 0.03), m.graphite, c, bevel=0.01)
    if antennas:
        for sx in (-1, 1):
            cyl("ap_ant", (x + sx * 0.42, y + 0.26, z + 0.62), 0.04, 0.9, m.soot, c,
                rot=(0, sx * 7, 0))
            sphere("ap_tip", (x + sx * 0.475, y + 0.26, z + 1.07), 0.055, m.soot, c)
    sphere("ap_led", (x - 0.38, y - 0.37, z + 0.02), 0.05, led, c)


def group(coll, rot=(0, 0, 0), loc=(0, 0, 0)):
    """Parent everything in coll to one empty so the prop can be posed."""
    piv = bpy.data.objects.new("pivot", None)
    coll.objects.link(piv)
    for o in list(coll.objects):
        if o is not piv and o.parent is None:
            o.parent = piv
    piv.rotation_euler = [math.radians(a) for a in rot]
    piv.location = loc
    return piv


# ---------------------------------------------------------------- props ----
def p_camera(m, c):
    """A bullet security camera: body, brass lens ring, dark glass, red LED,
    a hood and a little wall arm."""
    body = cyl("body", (0, 0, 0), 0.52, 1.6, m.ivory, c, rot=(90, 0, 0), bevel=0.05)
    cyl("hood", (0, -0.55, 0.12), 0.56, 0.5, m.graphite, c, rot=(90, 0, 0), bevel=0.03)
    ring("lens_ring", (0, -0.86, 0), 0.34, 0.06, m.brass, c, rot=(90, 0, 0))
    cyl("lens", (0, -0.84, 0), 0.30, 0.08, m.glass, c, rot=(90, 0, 0))
    sphere("iris", (0, -0.80, 0), 0.14, m.soot, c)
    sphere("led", (0.30, -0.82, 0.44), 0.05, m.led_red, c)
    cyl("neck", (0, 0.45, -0.62), 0.09, 0.5, m.graphite, c)
    box("foot", (0, 0.45, -0.92), (0.7, 0.5, 0.1), m.graphite, c, bevel=0.02)
    cyl("back_cap", (0, 0.84, 0), 0.46, 0.12, m.graphite, c, rot=(90, 0, 0), bevel=0.03)
    group(c, rot=(0, 0, 32))


def p_bodycam(m, c):
    """A chest-worn body camera: an upright slab, one big lens, a status LED
    and the clip at the back."""
    box("body", (0, 0, 0), (1.05, 0.46, 1.5), m.graphite, c, bevel=0.09)
    box("face", (0, -0.24, 0.05), (0.86, 0.04, 1.2), m.soot, c, bevel=0.015)
    ring("lens_ring", (0, -0.27, 0.36), 0.27, 0.045, m.brass, c, rot=(90, 0, 0))
    cyl("lens", (0, -0.26, 0.36), 0.23, 0.04, m.glass, c, rot=(90, 0, 0))
    sphere("iris", (0, -0.23, 0.36), 0.10, m.soot, c)
    sphere("led", (0.32, -0.27, -0.12), 0.05, m.led_red, c)
    box("button", (0, -0.27, -0.42), (0.34, 0.04, 0.14), m.ivory, c, bevel=0.015)
    box("clip", (0, 0.30, 0.2), (0.5, 0.08, 0.9), m.brass, c, bevel=0.02)
    box("clip_top", (0, 0.26, 0.62), (0.5, 0.16, 0.08), m.brass, c, bevel=0.02)
    group(c, rot=(0, 0, -22))


def p_platecam(m, c):
    """A plate reader: a long box camera with a hood, high on a pole."""
    cyl("pole", (0, 0.2, -0.95), 0.07, 1.9, m.graphite, c)
    box("mount", (0, 0.2, 0.08), (0.18, 0.3, 0.12), m.brass, c, bevel=0.02)
    box("body", (0, -0.05, 0.42), (0.56, 1.3, 0.5), m.ivory, c, rot=(8, 0, 0), bevel=0.05)
    box("hood", (0, -0.5, 0.62), (0.62, 0.5, 0.08), m.graphite, c, rot=(8, 0, 0), bevel=0.02)
    ring("lens_ring", (0, -0.70, 0.33), 0.17, 0.035, m.brass, c, rot=(98, 0, 0))
    cyl("lens", (0, -0.69, 0.33), 0.14, 0.04, m.glass, c, rot=(98, 0, 0))
    sphere("iris", (0, -0.66, 0.33), 0.06, m.soot, c)
    box("ir", (0, -0.70, 0.56), (0.34, 0.02, 0.08), m.glass, c, rot=(8, 0, 0), bevel=0.0)
    sphere("led", (0.2, -0.70, 0.18), 0.035, m.led_red, c)
    group(c, rot=(0, 0, 30))


def p_glasses(m, c):
    """Camera glasses: two rims, a bridge, the temples, and the small camera
    at the outer corner with its white indicator - the honest tell."""
    for s in (-1, 1):
        ring("rim", (s * 0.62, 0, 0), 0.5, 0.075, m.graphite, c, rot=(90, 0, 0))
        cyl("lens", (s * 0.62, 0.02, 0), 0.45, 0.04, m.glass, c, rot=(90, 0, 0))
        box("temple", (s * 1.1, 0.95, 0.12), (0.09, 1.9, 0.13), m.graphite, c, bevel=0.03)
        box("tip", (s * 1.1, 1.9, -0.05), (0.09, 0.32, 0.12), m.brass, c,
            rot=(-25, 0, 0), bevel=0.03)
    box("bridge", (0, -0.02, 0.18), (0.3, 0.1, 0.12), m.graphite, c, bevel=0.03)
    # The camera in the hinge, where the real ones put it.
    cyl("cam_ring", (-1.14, -0.02, 0.02), 0.13, 0.08, m.brass, c, rot=(90, 0, 0))
    cyl("cam", (-1.14, -0.05, 0.02), 0.09, 0.04, m.glass, c, rot=(90, 0, 0))
    sphere("cam_iris", (-1.14, -0.04, 0.02), 0.04, m.soot, c)
    sphere("led", (1.14, -0.06, 0.02), 0.04, m.led_white, c)
    group(c, rot=(-12, 0, 18), loc=(0, 0, 0.1))


def p_drone(m, c):
    """A quadcopter: body, four arms and motors, props, a camera gimbal
    underneath, red and green nav lights."""
    box("body", (0, 0, 0), (1.0, 1.3, 0.36), m.graphite, c, bevel=0.1)
    box("lid", (0, 0, 0.19), (0.7, 0.9, 0.06), m.ivory, c, bevel=0.03)
    for sx in (-1, 1):
        for sy in (-1, 1):
            ang = math.degrees(math.atan2(sy * 1.0, sx * 1.0))
            box("arm", (sx * 0.72, sy * 0.72, 0.0), (1.0, 0.16, 0.12), m.graphite, c,
                rot=(0, 0, ang), bevel=0.03)
            cyl("motor", (sx * 1.12, sy * 1.12, 0.1), 0.17, 0.22, m.soot, c, bevel=0.02)
            for k in range(2):
                box("prop", (sx * 1.12, sy * 1.12, 0.24), (1.0, 0.1, 0.02), m.ivory, c,
                    rot=(0, 0, 35 + k * 90 + (sx * sy) * 20), bevel=0.0)
            sphere("nav", (sx * 1.12, sy * 1.12, -0.04), 0.05,
                   m.led_red if sy < 0 else m.led_green, c)
    # Gimbal and lens under the nose.
    sphere("gimbal", (0, -0.6, -0.25), 0.22, m.soot, c)
    ring("gimbal_ring", (0, -0.78, -0.25), 0.12, 0.03, m.brass, c, rot=(90, 0, 0))
    cyl("gimbal_lens", (0, -0.78, -0.25), 0.1, 0.04, m.glass, c, rot=(90, 0, 0))
    for s in (-1, 1):
        box("leg", (s * 0.36, 0.2, -0.33), (0.08, 0.6, 0.3), m.soot, c, bevel=0.02)
    # A touch smaller than the rest: four rotors reach further than any
    # other prop, and the front-right blade left the frame at full size.
    group(c, rot=(14, 0, 28), loc=(0, 0, 0.05)).scale = (0.84, 0.84, 0.84)


def p_tag(m, c):
    """A tracker tag: a white disc in a brass rim on a keyring, seen tilted
    so it reads as a disc and not a dot."""
    cyl("back", (0, 0, -0.05), 0.82, 0.22, m.graphite, c, bevel=0.06)
    cyl("face", (0, 0, 0.12), 0.72, 0.14, m.ivory, c, bevel=0.06)
    ring("rim", (0, 0, 0.1), 0.78, 0.035, m.brass, c)
    sphere("speaker", (0, 0, 0.2), 0.07, m.soot, c)
    ring("keyring", (0.95, 0, 0.0), 0.3, 0.035, m.brass, c, rot=(0, 90, 0))
    ring("waves", (0, 0, 0.19), 0.42, 0.012, m.wave_gold, c)
    group(c, rot=(55, 0, 22), loc=(0, 0, 0.1))


def p_flipper(m, c):
    """A hobbyist multi-tool handheld: the orange shell, a small screen,
    the d-pad and the back button. A shape, not a logo."""
    box("shell", (0, 0, 0), (0.9, 0.42, 2.0), m.orange, c, bevel=0.14)
    box("bezel", (0, -0.21, 0.52), (0.7, 0.04, 0.72), m.soot, c, bevel=0.02)
    box("screen", (0, -0.235, 0.52), (0.6, 0.02, 0.56), m.paper, c, bevel=0.0)
    # The screen says something small: two dots and a line, like the keeper.
    for s in (-1, 1):
        box("pixel", (s * 0.14, -0.25, 0.60), (0.08, 0.01, 0.1), m.ink, c, bevel=0.0)
    box("mouth", (0, -0.25, 0.44), (0.22, 0.01, 0.04), m.ink, c, bevel=0.0)
    cyl("dpad", (0, -0.23, -0.35), 0.3, 0.08, m.soot, c, rot=(90, 0, 0), bevel=0.02)
    for (dx, dz) in ((0.17, 0), (-0.17, 0), (0, 0.17), (0, -0.17)):
        box("key", (dx, -0.27, -0.35 + dz), (0.11, 0.03, 0.11), m.graphite, c, bevel=0.015)
    cyl("ok", (0, -0.27, -0.35), 0.08, 0.03, m.ivory, c, rot=(90, 0, 0))
    cyl("back", (0.32, -0.23, -0.72), 0.08, 0.04, m.soot, c, rot=(90, 0, 0))
    box("pins", (0, 0.02, 1.02), (0.6, 0.2, 0.08), m.brass, c, bevel=0.01)
    sphere("led", (-0.32, -0.23, -0.72), 0.04, m.led_green, c)
    group(c, rot=(-10, 0, -22))


def p_pwnagotchi(m, c):
    """A pocket Wi-Fi sniffer: a bare board with an e-paper face on top,
    pin header and a port. The face is a face: that is the point of it."""
    box("board", (0, 0, 0), (1.9, 1.0, 0.1), m.board, c, bevel=0.02)
    box("hat", (0, 0.02, 0.17), (1.8, 0.9, 0.08), m.soot, c, bevel=0.02)
    box("paper", (0, 0.02, 0.23), (1.5, 0.7, 0.03), m.paper, c, bevel=0.0)
    # (^_^) in ink.
    for s in (-1, 1):
        box("eye", (s * 0.42, 0.14, 0.26), (0.14, 0.05, 0.02), m.ink, c, rot=(0, 0, s * 25), bevel=0.0)
        box("eye2", (s * 0.42 + s * 0.09, 0.08, 0.26), (0.14, 0.05, 0.02), m.ink, c, rot=(0, 0, -s * 25), bevel=0.0)
    box("mouth", (0, -0.14, 0.26), (0.3, 0.05, 0.02), m.ink, c, bevel=0.0)
    box("header", (0, 0.44, 0.1), (1.5, 0.08, 0.16), m.soot, c, bevel=0.0)
    for i in range(10):
        box("pin", (-0.9 + i * 0.2, 0.44, 0.22), (0.03, 0.03, 0.14), m.brass, c, bevel=0.0)
    box("port", (0.7, -0.48, 0.05), (0.26, 0.14, 0.1), m.brass, c, bevel=0.01)
    box("port2", (0.2, -0.48, 0.05), (0.26, 0.14, 0.1), m.brass, c, bevel=0.01)
    cyl("antenna", (-0.85, -0.3, 0.45), 0.03, 0.6, m.soot, c)
    sphere("led", (-0.8, 0.4, 0.09), 0.035, m.led_green, c)
    group(c, rot=(42, 0, -18), loc=(0, 0, 0.1))


def p_toolbox(m, c):
    """Unknown radio gear: a black box with two antennas and a light. It is
    deliberately generic - the device knows the kind, not the make."""
    box("body", (0, 0, 0), (1.5, 0.9, 0.5), m.soot, c, bevel=0.07)
    box("lid", (0, 0, 0.26), (1.3, 0.72, 0.04), m.graphite, c, bevel=0.015)
    for s in (-1, 1):
        cyl("ant_base", (s * 0.55, 0.35, 0.3), 0.07, 0.12, m.brass, c)
        cyl("ant", (s * 0.6, 0.35, 0.95), 0.045, 1.2, m.soot, c, rot=(0, s * 8, 0), bevel=0.0)
        sphere("ant_tip", (s * 0.68, 0.35, 1.55), 0.06, m.soot, c)
    box("port", (0.5, -0.46, -0.05), (0.3, 0.06, 0.16), m.brass, c, bevel=0.01)
    box("port2", (0.1, -0.46, -0.05), (0.3, 0.06, 0.16), m.brass, c, bevel=0.01)
    sphere("led", (-0.55, -0.46, 0.08), 0.045, m.led_green, c)
    group(c, rot=(12, 0, 26), loc=(0, 0, -0.2))


def p_attack(m, c):
    """Something transmitting at the room: a mast on a base, and the red
    waves coming off it. The waves are the message."""
    box("base", (0, 0, -0.9), (1.1, 0.9, 0.3), m.soot, c, bevel=0.05)
    cyl("mast", (0, 0, 0.1), 0.06, 1.7, m.graphite, c)
    sphere("tip", (0, 0, 0.98), 0.1, m.led_red, c)
    for r, w in ((0.42, 0.03), (0.74, 0.028), (1.06, 0.025)):
        arc("wave_l", (0, 0, 0.98), r, 125, 235, w, m.wave_red, c)
        arc("wave_r", (0, 0, 0.98), r, -55, 55, w, m.wave_red, c)
    for s in (-1, 1):
        cyl("brace", (s * 0.22, 0, -0.55), 0.035, 0.5, m.graphite, c, rot=(0, s * 28, 0))
    group(c, rot=(0, 0, 18), loc=(0, 0, -0.5))


def p_leak(m, c):
    """A phone in a pocket, listing the places it has been: a dark slab
    with a lit screen and gold waves leaving its top edge."""
    box("slab", (0, 0, 0), (1.0, 0.16, 2.0), m.graphite, c, bevel=0.09)
    box("screen", (0, -0.085, 0.02), (0.86, 0.02, 1.82), m.screen, c, bevel=0.02)
    cyl("cam", (-0.3, -0.09, 0.78), 0.06, 0.02, m.glass, c, rot=(90, 0, 0))
    box("cam_block", (0.3, 0.1, 0.72), (0.3, 0.06, 0.3), m.soot, c, bevel=0.03)
    cyl("cam_back", (0.3, 0.14, 0.72), 0.09, 0.02, m.glass, c, rot=(90, 0, 0))
    for r, w in ((0.35, 0.028), (0.62, 0.026), (0.9, 0.024)):
        arc("wave", (0.5, 0, 1.0), r, 15, 95, w, m.wave_gold, c)
    group(c, rot=(-8, 0, -24), loc=(-0.2, 0, -0.5))


# ---- the attacks: one object each, so the card shows WHICH --------------
#
# Every attack used to share the transmitting mast. Somebody whose phone has
# just been thrown off the Wi-Fi and somebody standing next to a fake copy of
# their network were shown the same picture. Each kind gets its own now, and
# each is the plainest object that says what is being done.

def p_deauth(m, c):
    """Kicked off Wi-Fi: a phone whose signal is crossed out."""
    box("slab", (-0.3, 0, -0.1), (1.0, 0.16, 1.9), m.graphite, c, bevel=0.09)
    box("screen", (-0.3, -0.085, -0.08), (0.86, 0.02, 1.72), m.screen, c, bevel=0.02)
    for r, w in ((0.3, 0.03), (0.52, 0.028), (0.74, 0.026)):
        arc("wave", (-0.3, -0.12, -0.45), r, 40, 140, w, m.ivory, c)
    sphere("dot", (-0.3, -0.12, -0.45), 0.07, m.ivory, c)
    # The no-entry sign over it: the connection is being refused.
    cyl("sign", (0.42, -0.3, 0.62), 0.5, 0.1, m.red, c, rot=(90, 0, 0), bevel=0.02)
    box("bar", (0.42, -0.37, 0.62), (0.64, 0.05, 0.16), m.ivory, c, bevel=0.02)
    sphere("glow", (0.42, -0.2, 0.62), 0.05, m.led_red, c)
    group(c, rot=(-6, 0, -16), loc=(0, 0, 0))


def p_twin(m, c):
    """A copycat network: the real access point, and a dark one beside it
    with little horns, pretending to be it."""
    router(m, c, (-0.55, 0.42, 0.05), m.ivory, m.led_green)
    router(m, c, (0.5, -0.32, -0.2), m.soot, m.led_red)
    for sx in (-1, 1):
        cone("horn", (0.5 + sx * 0.3, -0.5, 0.1), 0.085, 0.26, m.red, c, rot=(-12, sx * 14, 0))
    group(c, rot=(14, 0, 24), loc=(0, 0, -0.1))


def p_flood(m, c):
    """A flood of fake networks: a heap of little access points that were
    not there a minute ago, all shouting."""
    spots = ((-0.75, 0.35, -0.45, 8), (0.1, 0.45, -0.45, -12), (0.85, 0.2, -0.45, 20),
             (-0.4, -0.25, -0.45, -18), (0.5, -0.35, -0.45, 6),
             (-0.2, 0.2, -0.12, 14), (0.4, 0.05, -0.12, -22), (0.05, 0.1, 0.2, 5))
    for i, (x, y, z, yaw) in enumerate(spots):
        box("mini", (x, y, z), (0.62, 0.42, 0.24), m.ivory if i % 3 else m.graphite, c,
            rot=(0, 0, yaw), bevel=0.05)
        cyl("mini_ant", (x + 0.2, y + 0.12, z + 0.34), 0.025, 0.42, m.soot, c)
        sphere("mini_led", (x - 0.2, y - 0.2, z + 0.02), 0.04, m.wave_gold, c)
    for r, w in ((0.5, 0.028), (0.82, 0.026), (1.14, 0.024)):
        arc("shout", (0.05, 0.1, 0.45), r, 35, 145, w, m.wave_gold, c)
    group(c, rot=(16, 0, 20), loc=(0, 0, -0.2))


def p_karma(m, c):
    """A fake hotspot fishing for phones: an access point with a rod, a
    line and a brass hook."""
    router(m, c, (-0.25, 0.25, -0.45), m.soot, m.led_red, antennas=False)
    cyl("stub", (-0.6, 0.5, 0.0), 0.04, 0.6, m.soot, c)
    wire("rod", [(-0.05, 0.3, -0.25), (0.25, 0.0, 0.55), (0.7, -0.35, 1.05)], 0.035,
         m.graphite, c)
    wire("line", [(0.7, -0.35, 1.05), (0.7, -0.35, 0.05)], 0.012, m.ivory, c)
    arc("hook", (0.52, -0.35, 0.02), 0.18, 10, -200, 0.04, m.brass, c)
    sphere("barb", (0.7, -0.35, 0.05), 0.05, m.brass, c)
    for r, w in ((0.3, 0.022), (0.5, 0.02)):
        arc("lure", (0.52, -0.38, -0.05), r, 200, 340, w, m.wave_red, c)
    group(c, rot=(8, 0, 18), loc=(-0.1, 0, -0.15))


def p_jam(m, c):
    """Jamming: a mast throwing jagged noise instead of signal."""
    box("base", (0, 0, -0.95), (1.1, 0.9, 0.3), m.soot, c, bevel=0.05)
    cyl("mast", (0, 0, 0.0), 0.06, 1.6, m.graphite, c)
    sphere("tip", (0, 0, 0.85), 0.1, m.led_red, c)
    for sx in (-1, 1):
        for k, (r0, zz) in enumerate(((0.3, 0.85), (0.3, 0.45), (0.3, 1.25))):
            pts = []
            for j in range(6):
                pts.append((sx * (r0 + j * 0.2), 0.0,
                            zz + (0.13 if j % 2 else -0.13) * (1.0 - k * 0.15)))
            wire("bolt", pts, 0.03, m.wave_red, c)
    group(c, rot=(0, 0, 16), loc=(0, 0, -0.2))


def p_harvest(m, c):
    """Password theft: a padlock, and its key being lifted away."""
    box("lock", (-0.4, 0, -0.35), (1.0, 0.42, 0.85), m.brass, c, bevel=0.1)
    arc("shackle", (-0.4, 0, 0.08), 0.32, 0, 180, 0.075, m.steel, c)
    cyl("hole", (-0.4, -0.22, -0.3), 0.1, 0.04, m.soot, c, rot=(90, 0, 0))
    box("slot", (-0.4, -0.22, -0.48), (0.07, 0.04, 0.22), m.soot, c, bevel=0.0)
    # The key, up and to the right, leaving.
    ring("key_bow", (0.62, -0.2, 0.62), 0.2, 0.06, m.steel, c, rot=(90, 0, 0))
    box("key_shaft", (0.62, -0.2, 0.12), (0.09, 0.07, 0.62), m.steel, c, bevel=0.02)
    box("key_tooth1", (0.75, -0.2, -0.08), (0.2, 0.07, 0.09), m.steel, c, bevel=0.01)
    box("key_tooth2", (0.73, -0.2, 0.1), (0.16, 0.07, 0.09), m.steel, c, bevel=0.01)
    for r, w in ((0.36, 0.024), (0.56, 0.022)):
        arc("taken", (0.62, -0.24, 0.62), r, 20, 110, w, m.wave_red, c)
    group(c, rot=(0, 0, -14), loc=(-0.05, 0, 0.0))


def p_changed(m, c):
    """This network is not what it was: an access point with a warning
    triangle standing on it."""
    router(m, c, (0, 0.15, -0.5), m.ivory, m.wave_gold)
    cyl("tri", (0.05, -0.28, 0.42), 0.62, 0.1, m.yellow, c, rot=(90, 0, 0), verts=3,
        bevel=0.03)
    box("bang", (0.05, -0.36, 0.5), (0.1, 0.05, 0.34), m.ink, c, bevel=0.02)
    sphere("bang_dot", (0.05, -0.36, 0.22), 0.07, m.ink, c)
    group(c, rot=(8, 0, 18), loc=(0, 0, 0.0))


def p_whisper(m, c):
    """A hidden sound beacon: a small speaker and the tone nobody hears."""
    box("cab", (-0.35, 0.05, -0.1), (0.95, 0.62, 1.35), m.graphite, c, bevel=0.1)
    ring("cone_ring", (-0.35, -0.28, 0.15), 0.3, 0.05, m.brass, c, rot=(90, 0, 0))
    cyl("cone", (-0.35, -0.27, 0.15), 0.27, 0.05, m.soot, c, rot=(90, 0, 0))
    sphere("dust", (-0.35, -0.3, 0.15), 0.09, m.graphite, c)
    cyl("tweet", (-0.35, -0.28, -0.45), 0.12, 0.05, m.soot, c, rot=(90, 0, 0))
    for r, w in ((0.42, 0.026), (0.7, 0.024), (0.98, 0.022)):
        # Dashed: two short arcs each, a sound that is there and is not.
        arc("tone_a", (-0.05, -0.3, 0.15), r, -38, -8, w, m.wave_gold, c)
        arc("tone_b", (-0.05, -0.3, 0.15), r, 8, 38, w, m.wave_gold, c)
    group(c, rot=(-4, 0, -20), loc=(-0.1, 0, 0.0))


# ---- the checks that find no one thing ------------------------------------
#
# Five checks had no picture, because what they report is not an object: a
# grade, a guard, a list, a load, a direction. Their pages showed the small
# line glyph beside the keeper while every other page showed a model. Each
# gets the plainest object that says what the check DOES. None is an attack,
# so none is red: ivory, brass, and the green and gold of a thing at work.

def p_tamper(m, c):
    """Somebody else's hand in a network: an access point, and a spanner at
    work on it."""
    router(m, c, (-0.25, 0.3, -0.45), m.ivory, m.led_red)
    box("handle", (0.35, -0.4, 0.0), (0.17, 0.09, 1.1), m.steel, c, rot=(0, 30, 0),
        bevel=0.03)
    ring("jaw", (0.69, -0.4, 0.6), 0.2, 0.08, m.steel, c, rot=(90, 0, 0))
    ring("eye", (0.04, -0.4, -0.53), 0.11, 0.05, m.steel, c, rot=(90, 0, 0))
    group(c, rot=(8, 0, 16), loc=(0, 0, 0.05))


def p_spam(m, c):
    """Bluetooth spam: a phone buried in popups, the front one wearing the
    Bluetooth rune."""
    box("slab", (0, 0, 0), (1.15, 0.16, 2.1), m.graphite, c, bevel=0.09)
    box("screen", (0, -0.085, 0), (1.0, 0.02, 1.92), m.screen, c, bevel=0.02)
    for x, y, z, turn in ((-0.42, -0.24, 0.62, -9), (0.46, -0.36, -0.62, 8)):
        box("popup", (x, y, z), (1.0, 0.06, 0.52), m.ivory, c, rot=(0, turn, 0), bevel=0.05)
        box("line", (x + 0.08, y - 0.04, z + 0.08), (0.56, 0.02, 0.07), m.ink, c,
            rot=(0, turn, 0), bevel=0.005)
        box("line2", (x + 0.02, y - 0.04, z - 0.09), (0.38, 0.02, 0.07), m.steel, c,
            rot=(0, turn, 0), bevel=0.005)
    blue = principled("bt_blue", "#1E6BFF", rough=0.35, coat=0.6,
                      emit="#1E6BFF", emit_w=0.35)
    cyl("badge", (0.06, -0.52, 0.04), 0.56, 0.1, blue, c, rot=(90, 0, 0), bevel=0.02)
    x, y, z = 0.06, -0.6, 0.04
    wire("rune", [(x - 0.19, y, z + 0.18), (x + 0.19, y, z - 0.18), (x, y, z - 0.38),
                  (x, y, z + 0.38), (x + 0.19, y, z + 0.18), (x - 0.19, y, z - 0.18)],
         0.045, m.led_white, c)
    group(c, rot=(-6, 0, -14), loc=(0, 0, 0))


def p_census(m, c):
    """Weak networks: an access point, and beside it a padlock standing
    open."""
    router(m, c, (-0.38, 0.42, -0.42), m.ivory, m.led_green)
    lx, ly, lz = 0.42, -0.32, -0.22
    box("lock", (lx, ly, lz), (0.84, 0.38, 0.68), m.brass, c, bevel=0.09)
    cyl("hole", (lx, ly - 0.2, lz + 0.06), 0.09, 0.04, m.soot, c, rot=(90, 0, 0))
    box("slot", (lx, ly - 0.2, lz - 0.1), (0.06, 0.04, 0.2), m.soot, c, bevel=0.0)
    # The shackle, lifted: one leg still in the body, the other hanging free
    # well clear of it. The gap is the whole message.
    r, top = 0.25, lz + 0.84
    pts = [(lx - r, ly, lz + 0.2), (lx - r, ly, top)]
    for i in range(1, 16):
        a = math.radians(180 - i * 180 / 16)
        pts.append((lx + r * math.cos(a), ly, top + r * math.sin(a)))
    pts += [(lx + r, ly, top), (lx + r, ly, top - 0.1)]
    wire("shackle", pts, 0.07, m.steel, c)
    group(c, rot=(8, 0, 18), loc=(0, 0, 0.0))


def shield_outline(w, top, shoulder, tip):
    """A heater shield, anticlockwise from its top-left corner."""
    left = [(-w, top), (-w, shoulder)]
    n = 10
    for i in range(1, n):
        t = i / n
        left.append((-w * (1.0 - t ** 1.7), shoulder + (tip - shoulder) * t))
    right = [(-x, z) for x, z in reversed(left)]
    return left + [(0.0, tip)] + right


def p_ward(m, c):
    """Guard one network: an access point, and a shield held in front of it."""
    router(m, c, (-0.3, 0.4, -0.35), m.ivory, m.led_green)
    plate("shield", (0.3, -0.3, -0.1), shield_outline(0.62, 0.62, 0.1, -0.85), 0.12,
          m.brass, c, bevel=0.04)
    plate("field", (0.3, -0.37, -0.08), shield_outline(0.48, 0.5, 0.1, -0.64), 0.04,
          m.ivory, c, bevel=0.015)
    sphere("boss", (0.3, -0.4, 0.05), 0.12, m.brass, c, scale=(1, 0.6, 1))
    group(c, rot=(6, 0, 16), loc=(0, 0, 0.05))


def p_roster(m, c):
    """Devices around you: a laptop, a phone and a little speaker, the
    ordinary things a room is full of."""
    # The laptop, open, at the back.
    box("lap_base", (0.05, 0.15, -0.62), (1.45, 0.95, 0.09), m.ivory, c, bevel=0.03)
    box("lap_keys", (0.05, 0.1, -0.57), (1.2, 0.5, 0.02), m.soot, c, bevel=0.0)
    box("lap_lid", (0.05, 0.75, -0.1), (1.45, 0.07, 1.06), m.ivory, c,
        rot=(-14, 0, 0), bevel=0.03)
    box("lap_screen", (0.05, 0.71, -0.09), (1.3, 0.02, 0.9), m.screen, c,
        rot=(-14, 0, 0), bevel=0.0)
    # The phone, standing at the front left, turned a little toward us.
    yaw = math.radians(-24)
    fx, fy = math.sin(yaw), -math.cos(yaw)
    px, py, pz = -0.62, -0.5, -0.12
    box("phone", (px, py, pz), (0.54, 0.1, 1.08), m.graphite, c, rot=(0, 0, -24), bevel=0.045)
    box("phone_screen", (px + fx * 0.05, py + fy * 0.05, pz), (0.45, 0.02, 0.96),
        m.screen, c, rot=(0, 0, -24), bevel=0.01)
    # The speaker, front right: a dark grille under a pale cap.
    cyl("spk", (0.72, -0.5, -0.36), 0.32, 0.6, m.soot, c, bevel=0.05)
    cyl("spk_cap", (0.72, -0.5, -0.04), 0.32, 0.1, m.ivory, c, bevel=0.03)
    ring("spk_ring", (0.72, -0.5, -0.1), 0.325, 0.025, m.brass, c)
    sphere("spk_led", (0.72, -0.5, 0.02), 0.06, m.led_green, c, scale=(1, 1, 0.4))
    group(c, rot=(10, 0, 14), loc=(0, 0, 0.1))


def p_spectrum(m, c):
    """How busy the air is: a row of bars on a block, one channel each, the
    busy ones tall."""
    box("base", (0, 0, -0.85), (2.1, 0.7, 0.2), m.graphite, c, bevel=0.05)
    heights = (0.45, 0.8, 1.4, 1.05, 0.65, 0.35)
    for i, hgt in enumerate(heights):
        x = -0.8 + i * 0.32
        mat = m.brass if hgt == max(heights) else m.ivory
        box("bar", (x, 0, -0.75 + hgt / 2), (0.24, 0.3, hgt), mat, c, bevel=0.03)
        box("cap", (x, 0, -0.75 + hgt + 0.02), (0.2, 0.26, 0.04), m.wave_gold, c,
            bevel=0.0)
    sphere("led", (-0.85, -0.36, -0.85), 0.045, m.led_green, c)
    group(c, rot=(6, 0, 20), loc=(0, 0, 0.1))


def p_locate(m, c):
    """Find a transmitter: a handheld finder, its needle swung toward the
    radio it is hearing."""
    box("body", (-0.2, 0, -0.2), (1.15, 0.4, 1.75), m.graphite, c, bevel=0.14)
    cyl("stub", (-0.55, 0.0, 0.85), 0.07, 0.5, m.soot, c)
    ring("dial_ring", (-0.2, -0.22, 0.12), 0.42, 0.05, m.brass, c, rot=(90, 0, 0))
    cyl("dial", (-0.2, -0.21, 0.12), 0.4, 0.04, m.ivory, c, rot=(90, 0, 0))
    # The needle: a flat pointer, aimed up and to the right at the signal.
    for ang, mat, ln in ((45, m.orange, 0.36), (225, m.ink, 0.24)):
        a = math.radians(ang)
        o = cone("needle", (-0.2 + math.sin(a) * ln / 2, -0.25,
                            0.12 + math.cos(a) * ln / 2), 0.09, ln, mat, c,
                 rot=(0, ang, 0), verts=4)
        o.scale = (1, 0.25, 1)
    cyl("hub", (-0.2, -0.26, 0.12), 0.055, 0.04, m.brass, c, rot=(90, 0, 0))
    for s in (-1, 1):
        box("key", (-0.2 + s * 0.22, -0.21, -0.62), (0.3, 0.04, 0.16), m.ivory, c,
            bevel=0.02)
    sphere("led", (-0.2, -0.21, -0.88), 0.045, m.led_green, c)
    # The radio it is walking toward, and its signal arriving.
    sphere("source", (0.95, -0.2, 1.0), 0.08, m.wave_gold, c)
    for r, w in ((0.3, 0.028), (0.54, 0.026), (0.78, 0.024)):
        arc("signal", (0.95, -0.2, 1.0), r, 195, 255, w, m.wave_gold, c)
    group(c, rot=(-6, 0, -18), loc=(-0.05, 0, -0.1))


# ---- the tools: pages that are not checks at all --------------------------
#
# Settings, the survey of the place, the ring editor, the ledger of findings
# and the red team's mirror are lenses too, and their pages are the same
# card. Each gets the object somebody would draw for it on a whiteboard.

def gear(name, at, r, teeth, depth, mat, bore, c, turn=0.0):
    """A cog facing the camera: a disc, its teeth, and a dark bore."""
    x, y, z = at
    cyl(name, at, r, depth, mat, c, rot=(90, 0, 0), bevel=0.03)
    for i in range(teeth):
        a = math.radians(turn + i * 360.0 / teeth)
        box(name + "_tooth", (x + (r + 0.05) * math.cos(a), y,
                              z + (r + 0.05) * math.sin(a)),
            (r * 0.42, depth, r * 0.36), mat, c,
            rot=(0, -math.degrees(a), 0), bevel=0.025)
    cyl(name + "_bore", (x, y - depth / 2, z), r * 0.34, 0.03, bore, c,
        rot=(90, 0, 0))


def p_system(m, c):
    """System: two cogs in mesh, the workings."""
    gear("cog", (-0.28, 0, 0.18), 0.62, 8, 0.24, m.brass, m.soot, c)
    gear("pinion", (0.63, -0.02, -0.62), 0.36, 6, 0.24, m.ivory, m.soot, c, turn=12)
    group(c, rot=(0, 0, 20), loc=(0, 0, 0.0))


def p_survey(m, c):
    """Survey: a folded map of the place, and a pin stuck in it."""
    fold, pitch = 26, 0.61
    rolls = (fold, -fold, fold)

    def on(x, y, lift=0.035):
        """A point on the folded sheet, a hair above the paper."""
        i = min(2, max(0, int(round(x / pitch)) + 1))
        dx = x - (i - 1) * pitch
        slope = math.tan(math.radians(fold)) * (-1 if rolls[i] > 0 else 1)
        return (x, y, dx * slope + lift)

    for i, roll in enumerate(rolls):
        box("panel", ((i - 1) * pitch, 0, 0.0), (0.68, 1.5, 0.035), m.paper, c,
            rot=(0, roll, 0), bevel=0.0)
    # Two roads and a block, in ink: enough to be a map and not a napkin.
    # The roads bend only on the folds, so they lie on the paper.
    wire("road", [on(-0.9, -0.5), on(-0.32, -0.25), on(0.32, -0.45), on(0.9, -0.1)],
         0.028, m.ink, c)
    wire("road2", [on(-0.5, 0.65), on(-0.32, -0.25)], 0.028, m.ink, c)
    box("block", on(0.64, 0.42, 0.03), (0.34, 0.26, 0.02), m.brass, c,
        rot=(0, rolls[2], 0), bevel=0.0)
    px, py, pz = on(0.12, 0.12, 0.0)
    cone("pin_point", (px, py, pz + 0.31), 0.2, 0.62, m.orange, c, rot=(180, 0, 0))
    sphere("pin_head", (px, py, pz + 0.68), 0.27, m.orange, c)
    group(c, rot=(48, 0, -16), loc=(0, 0, -0.1))


def p_ring(m, c):
    """Ring: the ring of watches as a dial - eight places, some carried and
    some not, and the knob that chooses."""
    carried = (1, 1, 0, 1, 1, 1, 0, 1)
    for i, on in enumerate(carried):
        a0 = 90 - 22.5 - i * 45 + 6
        arc("seg", (0, 0, 0), 0.92, a0, a0 + 33, 0.1,
            m.brass if on else m.graphite, c)
        if on:
            a = math.radians(a0 + 16.5)
            sphere("lit", (0.92 * math.cos(a), -0.1, 0.92 * math.sin(a)), 0.05,
                   m.led_green, c)
    cyl("knob", (0, -0.02, 0), 0.46, 0.22, m.ivory, c, rot=(90, 0, 0), bevel=0.05)
    cyl("knob_skirt", (0, 0.06, 0), 0.54, 0.1, m.graphite, c, rot=(90, 0, 0), bevel=0.02)
    box("mark", (0.2, -0.14, 0.2), (0.34, 0.03, 0.08), m.ink, c, rot=(0, -45, 0),
        bevel=0.01)
    group(c, rot=(-8, 0, -16), loc=(0, 0, 0.0))


def p_aegis(m, c):
    """Aegis: every finding so far on one clipboard, and the line under them."""
    box("board", (0, 0, 0), (1.3, 0.08, 1.8), m.graphite, c, bevel=0.05)
    box("sheet", (0, -0.05, -0.06), (1.12, 0.02, 1.52), m.paper, c, bevel=0.0)
    box("clip", (0, -0.08, 0.82), (0.56, 0.1, 0.2), m.brass, c, bevel=0.03)
    box("clip_top", (0, -0.08, 0.95), (0.26, 0.1, 0.14), m.brass, c, bevel=0.03)
    for i, tone in enumerate((m.led_green, m.wave_gold, m.led_green)):
        z = 0.38 - i * 0.34
        sphere("tone", (-0.36, -0.07, z), 0.075, tone, c, scale=(1, 0.4, 1))
        box("row", (0.12, -0.065, z), (0.62, 0.01, 0.09), m.ink, c, bevel=0.0)
    box("rule", (0, -0.065, -0.5), (0.92, 0.01, 0.035), m.ink, c, bevel=0.0)
    box("sum", (0.18, -0.065, -0.64), (0.5, 0.01, 0.12), m.ink, c, bevel=0.0)
    group(c, rot=(-12, 0, -20), loc=(0, 0, 0.0))


def p_footprint(m, c):
    """Footprint: a boot print, and how far the sound of it carries."""
    sole, heel = [], []
    for i in range(28):
        t = 2 * math.pi * i / 28
        sole.append(((0.34 + 0.07 * math.sin(t)) * math.cos(t), 0.6 * math.sin(t)))
        # Squared off, as a heel is: a round one made the print a "!".
        heel.append((0.33 * math.copysign(abs(math.cos(t)) ** 0.55, math.cos(t)),
                     0.26 * math.copysign(abs(math.sin(t)) ** 0.55, math.sin(t))))
    # One line from heel to toe, leaning left; everything sits along it.
    lean = 12
    ux, uz = -math.sin(math.radians(lean)), math.cos(math.radians(lean))
    hx, hz = -0.22, -0.72
    sx, sz = hx + 0.96 * ux, hz + 0.96 * uz
    plate("sole", (sx, 0, sz), sole, 0.14, m.ivory, c, rot=(0, -lean, 0), bevel=0.04)
    plate("heel", (hx, 0, hz), heel, 0.14, m.ivory, c, rot=(0, -lean, 0), bevel=0.04)
    for d in (0.27, 0.0, -0.27):
        box("tread", (sx + d * ux, -0.075, sz + d * uz), (0.5, 0.02, 0.08),
            m.soot, c, rot=(0, -lean, 0), bevel=0.0)
    box("tread_h", (hx, -0.075, hz), (0.38, 0.02, 0.08), m.soot, c,
        rot=(0, -lean, 0), bevel=0.0)
    for r, w in ((0.5, 0.03), (0.8, 0.028), (1.1, 0.026)):
        arc("loud", (0.0, -0.05, -0.05), r, -32, 32, w, m.wave_gold, c)
    group(c, rot=(0, 0, -14), loc=(-0.15, 0, 0.0))


PROPS = {
    "camera": p_camera,
    "bodycam": p_bodycam,
    "platecam": p_platecam,
    "glasses": p_glasses,
    "drone": p_drone,
    "tag": p_tag,
    "flipper": p_flipper,
    "pwnagotchi": p_pwnagotchi,
    "toolbox": p_toolbox,
    "attack": p_attack,
    "leak": p_leak,
    "deauth": p_deauth,
    "twin": p_twin,
    "flood": p_flood,
    "karma": p_karma,
    "jam": p_jam,
    "harvest": p_harvest,
    "changed": p_changed,
    "whisper": p_whisper,
    "tamper": p_tamper,
    "spam": p_spam,
    "census": p_census,
    "ward": p_ward,
    "roster": p_roster,
    "spectrum": p_spectrum,
    "locate": p_locate,
    "system": p_system,
    "survey": p_survey,
    "ring": p_ring,
    "aegis": p_aegis,
    "footprint": p_footprint,
}


# ---------------------------------------------------------------- scene ----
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
        bg.inputs["Strength"].default_value = 0.5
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
        o.rotation_mode = "QUATERNION"
        o.rotation_quaternion = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y")
        bpy.context.scene.collection.objects.link(o)

    area("key", (-3.2, -4.5, 4.5), (0, 0, 0), 650, 3.5, "#FFF1DC")
    area("fill", (4.2, -3.8, 1.5), (0, 0, 0), 200, 4.5, "#FFE9CF")
    area("rim_l", (-2.8, 3.8, 3.0), (0, 0, 0), 800, 2.5, "#FFD9A0")
    area("rim_r", (2.8, 3.8, 3.0), (0, 0, 0), 800, 2.5, "#FFD9A0")


def build_camera():
    cam = bpy.data.cameras.new("cam")
    cam.lens = 72
    o = bpy.data.objects.new("cam", cam)
    target = Vector((0, 0, 0.05))
    o.location = target + Vector((1.5, -6.6, 2.6))
    o.rotation_mode = "QUATERNION"
    o.rotation_quaternion = (target - o.location).to_track_quat("-Z", "Y")
    bpy.context.scene.collection.objects.link(o)
    bpy.context.scene.camera = o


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
        print("props: GPU unavailable (%s), rendering on CPU" % e)
    sc.cycles.samples = SAMPLES
    sc.cycles.use_denoising = True
    sc.render.resolution_x = RES
    sc.render.resolution_y = RES
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"
    sc.view_settings.view_transform = "Standard"
    sc.view_settings.look = "None"


def render(name, path):
    sc = bpy.context.scene
    coll = bpy.data.collections.new("prop_" + name)
    sc.collection.children.link(coll)
    PROPS[name](Mats(), coll)
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    return coll


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    names = argv or list(PROPS)
    for n in names:
        if n not in PROPS:
            sys.exit("props: no such prop %r (have %s)" % (n, ", ".join(PROPS)))
    os.makedirs(OUT_DIR, exist_ok=True)
    reset()
    setup_render()
    build_world()
    build_lights()
    build_camera()
    for n in names:
        coll = render(n, os.path.join(OUT_DIR, n + ".png"))
        print("props: rendered", n)
        for o in list(coll.all_objects):
            bpy.data.objects.remove(o, do_unlink=True)
        bpy.data.collections.remove(coll)
    # The saved .blend has every prop in a row, to orbit and tune.
    for i, n in enumerate(PROPS):
        coll = bpy.data.collections.new("prop_" + n)
        bpy.context.scene.collection.children.link(coll)
        PROPS[n](Mats(), coll)
        for o in coll.objects:
            if o.parent is None:
                o.location.x += (i - len(PROPS) / 2) * 4.0
    bpy.context.scene.render.filepath = os.path.join(OUT_DIR, "")
    bpy.ops.wm.save_as_mainfile(filepath=BLEND, compress=True)
    print("props: saved", BLEND)


main()
