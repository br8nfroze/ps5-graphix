"""
Blender 5.2 LTS Procedural 3D Model Generator (v3 — Class-A PCHIP Surfacing):
NEW Tesla Roadster 2026 (CGTrader-inspired faceted wedge supercar with 4 rear
copper cold-gas thrusters, underbody hover nozzles, smooth C1 bronze-tinted
fastback canopy with flush painted roof arches & haunches, mirrorless fender
camera pods, crisp panel shut lines, and zero-overlap 5-twin-spoke
black/silver/copper directional aero wheels).

Outputs:
  - assets/models/tesla_roadster.blend
  - public/assets/models/tesla_roadster.glb
"""

import bpy
import bmesh
import math
import os
import sys
from mathutils import Vector, Matrix, Euler

GRAPHIX_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
BLEND_OUT = os.path.join(GRAPHIX_ROOT, "assets", "models", "tesla_roadster.blend")
GLB_OUT = os.path.join(GRAPHIX_ROOT, "public", "assets", "models", "tesla_roadster.glb")

Y_FRONT = 2.08
Y_REAR = -2.08

WF_Y = 1.29
WF_R = 0.332
WF_W = 0.245
WF_X = 0.805

WR_Y = -1.26
WR_R = 0.344
WR_W = 0.285
WR_X = 0.815


# ---------------------------------------------------------------------------
# Monotone Cubic Hermite Spline (Fritsch-Carlson PCHIP — C1 smooth, ZERO ripples!)
# ---------------------------------------------------------------------------
def clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


_PCHIP_CACHE = {}


def _build_pchip(pts_tuple):
    pts = sorted(pts_tuple, key=lambda p: p[0])
    n = len(pts)
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    h = [xs[i + 1] - xs[i] for i in range(n - 1)]
    d = [(ys[i + 1] - ys[i]) / h[i] if abs(h[i]) > 1e-9 else 0.0 for i in range(n - 1)]

    m = [0.0] * n
    if n == 2:
        m[0] = m[1] = d[0]
    else:
        for i in range(1, n - 1):
            if d[i - 1] * d[i] > 0.0:
                w1 = 2.0 * h[i] + h[i - 1]
                w2 = h[i] + 2.0 * h[i - 1]
                m[i] = (w1 + w2) / (w1 / d[i - 1] + w2 / d[i])
            else:
                m[i] = 0.0
        # Endpoints (non-overshooting one-sided slopes)
        m0 = ((2.0 * h[0] + h[1]) * d[0] - h[0] * d[1]) / (h[0] + h[1])
        if m0 * d[0] <= 0.0:
            m0 = 0.0
        elif abs(m0) > 3.0 * abs(d[0]):
            m0 = 3.0 * d[0]
        m[0] = m0

        mn = ((2.0 * h[-1] + h[-2]) * d[-1] - h[-1] * d[-2]) / (h[-1] + h[-2])
        if mn * d[-1] <= 0.0:
            mn = 0.0
        elif abs(mn) > 3.0 * abs(d[-1]):
            mn = 3.0 * d[-1]
        m[-1] = mn
    return xs, ys, h, m


def eval_pchip(y, pts):
    key = tuple(pts)
    cached = _PCHIP_CACHE.get(key)
    if cached is None:
        cached = _build_pchip(key)
        _PCHIP_CACHE[key] = cached
    xs, ys, h, m = cached
    if y <= xs[0]:
        return ys[0]
    if y >= xs[-1]:
        return ys[-1]
    # Binary search interval
    lo, hi = 0, len(xs) - 2
    while lo <= hi:
        mid = (lo + hi) // 2
        if xs[mid] <= y <= xs[mid + 1]:
            i = mid
            break
        elif y < xs[mid]:
            hi = mid - 1
        else:
            lo = mid + 1
    else:
        i = len(xs) - 2

    hi_len = h[i]
    t = (y - xs[i]) / hi_len if abs(hi_len) > 1e-9 else 0.0
    t2 = t * t
    t3 = t2 * t
    h00 = 2.0 * t3 - 3.0 * t2 + 1.0
    h10 = t3 - 2.0 * t2 + t
    h01 = -2.0 * t3 + 3.0 * t2
    h11 = t3 - t2
    return h00 * ys[i] + h10 * hi_len * m[i] + h01 * ys[i + 1] + h11 * hi_len * m[i + 1]


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def make_material(name, base_color, metallic=0.0, roughness=0.4, coat=0.0,
                  coat_roughness=0.05, emission=None, emission_strength=0.0):
    mat = bpy.data.materials.new(name=name)
    nt = mat.node_tree
    bsdf = nt.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = (*base_color, 1.0)
        bsdf.inputs["Metallic"].default_value = metallic
        bsdf.inputs["Roughness"].default_value = roughness
        if "Coat Weight" in bsdf.inputs:
            bsdf.inputs["Coat Weight"].default_value = coat
            bsdf.inputs["Coat Roughness"].default_value = coat_roughness
        if emission is not None and "Emission Color" in bsdf.inputs:
            bsdf.inputs["Emission Color"].default_value = (*emission, 1.0)
            bsdf.inputs["Emission Strength"].default_value = emission_strength
    return mat


def create_materials():
    return {
        "paint": make_material(
            "Paint_BodyMat", (0.93, 0.94, 0.96), metallic=0.18, roughness=0.12, coat=1.0, coat_roughness=0.03
        ),
        "glass": make_material(
            "Glass_CanopyMat", (0.23, 0.125, 0.052), metallic=0.28, roughness=0.03, coat=1.0, coat_roughness=0.015
        ),
        "carbon": make_material(
            "Carbon_TrimMat", (0.038, 0.041, 0.048), metallic=0.28, roughness=0.34, coat=0.18
        ),
        "copper": make_material(
            "Copper_ThrusterMat", (0.78, 0.45, 0.16), metallic=0.95, roughness=0.20, coat=0.45
        ),
        "amber": make_material(
            "Amber_MarkerMat", (1.0, 0.48, 0.04), metallic=0.1, roughness=0.14,
            emission=(1.0, 0.42, 0.02), emission_strength=3.8
        ),
        "plate": make_material(
            "Plate_WhiteMat", (0.89, 0.90, 0.92), metallic=0.05, roughness=0.40
        ),
        "tire": make_material(
            "Tire_RubberMat", (0.032, 0.034, 0.038), metallic=0.02, roughness=0.88
        ),
        "dark_rim": make_material(
            "DarkRim_AlloyMat", (0.038, 0.042, 0.050), metallic=0.88, roughness=0.15, coat=0.65
        ),
        "rim": make_material(
            "Rim_ForgedMat", (0.84, 0.86, 0.90), metallic=0.96, roughness=0.11, coat=0.85
        ),
        "rotor": make_material(
            "Rotor_SteelMat", (0.50, 0.52, 0.56), metallic=0.92, roughness=0.34
        ),
        "caliper": make_material(
            "Caliper_RedMat", (0.85, 0.07, 0.07), metallic=0.35, roughness=0.20, coat=0.85
        ),
        "headlight": make_material(
            "Headlight_LedMat", (0.96, 0.99, 1.0), metallic=0.1, roughness=0.06,
            emission=(0.88, 0.96, 1.0), emission_strength=4.5
        ),
        "taillight": make_material(
            "Taillight_LedMat", (0.98, 0.05, 0.10), metallic=0.1, roughness=0.06,
            emission=(1.0, 0.03, 0.08), emission_strength=5.8
        ),
    }


def link_obj(obj, parent=None):
    bpy.context.scene.collection.objects.link(obj)
    if parent is not None:
        obj.parent = parent
    return obj


def set_smooth_with_sharp_edges(obj, angle_deg=32.0):
    mesh = obj.data
    for p in mesh.polygons:
        p.use_smooth = True
    mod = obj.modifiers.new(name="EdgeSplit", type="EDGE_SPLIT")
    mod.use_edge_angle = True
    mod.split_angle = math.radians(angle_deg)
    mod.use_edge_sharp = True


def apply_modifiers(obj):
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    for mod in list(obj.modifiers):
        bpy.ops.object.modifier_apply(modifier=mod.name)
    obj.select_set(False)


# ---------------------------------------------------------------------------
# Class-A C1 Smooth Canopy Surface (ZERO ripples across windshield & fastback!)
# ---------------------------------------------------------------------------
CANOPY_Z_TOP = [
    (-1.86, 0.775),
    (-1.40, 0.915),
    (-0.78, 1.065),
    (-0.15, 1.135),
    ( 0.28, 1.070),
    ( 0.68, 0.885),
    ( 0.98, 0.715),
]
CANOPY_Z_BASE = [
    (-1.86, 0.750),
    (-1.25, 0.818),
    (-0.68, 0.835),
    ( 0.00, 0.772),
    ( 0.58, 0.732),
    ( 0.98, 0.704),
]
CANOPY_W_BASE = [
    (-1.86, 0.36),
    (-1.42, 0.51),
    (-0.92, 0.685),
    (-0.32, 0.815),
    ( 0.26, 0.812),
    ( 0.68, 0.745),
    ( 0.98, 0.648),
]


def canopy_surface_point(y, u):
    z_top = eval_pchip(y, CANOPY_Z_TOP)
    z_base = eval_pchip(y, CANOPY_Z_BASE)
    w_base = eval_pchip(y, CANOPY_W_BASE)
    au = abs(u)
    x = math.copysign(w_base * (au ** 0.88), u)
    arch = max(0.0, 1.0 - (au ** 2.40))
    z = z_base + (z_top - z_base) * (arch ** 0.68)
    return Vector((x, y, z))


def canopy_surface_normal(y, u):
    eps = 0.008
    p = canopy_surface_point(y, u)
    py = canopy_surface_point(clamp(y + eps, -1.86, 0.98), u)
    pu = canopy_surface_point(y, clamp(u + eps, -1.0, 1.0))
    n = (pu - p).cross(py - p)
    if n.length < 1e-8:
        return Vector((0.0, 0.0, 1.0))
    n.normalize()
    if n.z < 0 and abs(u) < 0.95:
        n = -n
    return n


# ---------------------------------------------------------------------------
# 1. Main Faceted Wedge Body Shell (C1 PCHIP Curves + Exact Booleans)
# ---------------------------------------------------------------------------
P_Z_FLOOR = [
    (-2.08, 0.230), (-1.78, 0.180), (-1.48, 0.135), (-1.15, 0.122),
    ( 1.35, 0.122), ( 1.84, 0.130), ( 2.08, 0.152),
]
P_W_FLOOR = [
    (-2.08, 0.72), (-1.78, 0.80), (-1.30, 0.845), ( 0.00, 0.845),
    ( 1.35, 0.81), ( 1.82, 0.73), ( 2.08, 0.62),
]
P_W_ROCKER = [
    (-2.08, 0.815), (-1.78, 0.890), (-1.30, 0.948), (-0.70, 0.930),
    ( 0.20, 0.912), ( 1.32, 0.916), ( 1.80, 0.840), ( 2.08, 0.695),
]
P_Z_ROCKER = [
    (-2.08, 0.275), (-1.78, 0.220), (-1.48, 0.162), (-1.15, 0.142),
    ( 1.35, 0.142), ( 1.84, 0.154), ( 2.08, 0.175),
]
# Crisp rising two-tone matte-black lower skirt (stays sleek & low up to front bumper!)
P_Z_SPLIT = [
    (-2.08, 0.595), (-1.78, 0.495), (-1.48, 0.390), (-1.15, 0.320),
    (-0.65, 0.260), ( 0.20, 0.220), ( 1.40, 0.215), ( 1.88, 0.220),
    ( 2.08, 0.228),
]
P_W_SPLIT = [
    (-2.08, 0.845), (-1.78, 0.908), (-1.28, 0.962), (-0.70, 0.944),
    ( 0.20, 0.930), ( 1.32, 0.938), ( 1.80, 0.865), ( 2.08, 0.710),
]
P_Z_MID = [
    (-2.08, 0.675), (-1.70, 0.640), (-1.20, 0.605), (-0.30, 0.545),
    ( 0.65, 0.515), ( 1.32, 0.525), ( 1.82, 0.485), ( 2.08, 0.445),
]
P_W_MID = [
    (-2.08, 0.858), (-1.74, 0.922), (-1.26, 0.968), (-0.65, 0.946),
    ( 0.25, 0.932), ( 1.32, 0.942), ( 1.80, 0.868), ( 2.08, 0.716),
]
P_Z_SHOULDER = [
    (-2.08, 0.748), (-1.70, 0.785), (-1.24, 0.828), (-0.55, 0.832),
    ( 0.20, 0.788), ( 0.88, 0.755), ( 1.29, 0.762), ( 1.68, 0.682),
    ( 1.94, 0.562), ( 2.08, 0.470),
]
P_W_SHOULDER = [
    (-2.08, 0.842), (-1.72, 0.895), (-1.24, 0.922), (-0.55, 0.896),
    ( 0.20, 0.878), ( 0.90, 0.882), ( 1.32, 0.888), ( 1.76, 0.822),
    ( 1.96, 0.745), ( 2.08, 0.688),
]
P_Z_RIDGE = [
    (-2.08, 0.758), (-1.70, 0.808), (-1.22, 0.862), (-0.55, 0.864),
    ( 0.20, 0.812), ( 0.92, 0.742), ( 1.30, 0.746), ( 1.68, 0.668),
    ( 1.94, 0.554), ( 2.08, 0.476),
]
P_W_RIDGE = [
    (-2.08, 0.65), (-1.72, 0.675), (-1.22, 0.705), (-0.55, 0.732),
    ( 0.20, 0.740), ( 0.90, 0.700), ( 1.30, 0.672), ( 1.70, 0.635),
    ( 1.96, 0.595), ( 2.08, 0.562),
]
P_Z_CENTER = [
    (-2.08, 0.770), (-1.70, 0.830), (-1.25, 0.890), (-0.55, 0.868),
    ( 0.20, 0.798), ( 0.92, 0.722), ( 1.32, 0.702), ( 1.70, 0.630),
    ( 1.96, 0.542), ( 2.08, 0.480),
]


def body_profile_curves(y):
    z_floor = eval_pchip(y, P_Z_FLOOR)
    w_floor = eval_pchip(y, P_W_FLOOR)
    w_rocker = eval_pchip(y, P_W_ROCKER)
    z_rocker = eval_pchip(y, P_Z_ROCKER)
    z_split = eval_pchip(y, P_Z_SPLIT)
    w_split = eval_pchip(y, P_W_SPLIT)
    z_mid = eval_pchip(y, P_Z_MID)
    w_mid = eval_pchip(y, P_W_MID)
    z_shoulder = eval_pchip(y, P_Z_SHOULDER)
    w_shoulder = eval_pchip(y, P_W_SHOULDER)
    z_ridge = eval_pchip(y, P_Z_RIDGE)
    w_ridge = eval_pchip(y, P_W_RIDGE)
    z_center = eval_pchip(y, P_Z_CENTER)

    return [
        (0.0,                           z_floor),
        (w_floor,                       z_floor),
        (w_rocker,                      z_rocker),
        (w_rocker * 1.004,              z_rocker + (z_split - z_rocker) * 0.48),
        (w_split,                       z_split),
        (w_mid,                         z_split + (z_mid - z_split) * 0.55),
        (w_mid,                         z_mid),
        (w_shoulder,                    z_shoulder),
        ((w_shoulder + w_ridge) * 0.5,  (z_shoulder + z_ridge) * 0.5 + 0.008),
        (w_ridge,                       z_ridge),
        (w_ridge * 0.50,                z_ridge + (z_center - z_ridge) * 0.65),
        (0.0,                           z_center),
    ]


def build_body_shell(mats):
    ys = []
    for i in range(20):
        ys.append(-2.08 + 0.54 * (i / 19.0))
    for i in range(48):
        ys.append(-1.51 + 2.52 * (i / 47.0))
    for i in range(30):
        ys.append(1.04 + 1.04 * (i / 29.0))

    bm = bmesh.new()
    rings = []
    n_prof = 12

    for y in ys:
        prof = body_profile_curves(y)
        ring = [bm.verts.new((0.0, y, prof[0][1]))]
        for idx in range(1, n_prof - 1):
            ring.append(bm.verts.new((prof[idx][0], y, prof[idx][1])))
        ring.append(bm.verts.new((0.0, y, prof[n_prof - 1][1])))
        for idx in range(n_prof - 2, 0, -1):
            ring.append(bm.verts.new((-prof[idx][0], y, prof[idx][1])))
        rings.append(ring)

    ring_len = len(rings[0])  # 22

    for r_idx in range(len(rings) - 1):
        r0 = rings[r_idx]
        r1 = rings[r_idx + 1]
        for k in range(ring_len):
            kn = (k + 1) % ring_len
            f = bm.faces.new((r0[k], r0[kn], r1[kn], r1[k]))
            f.material_index = 1 if k in (0, 1, 2, 3, 18, 19, 20, 21) else 0

    def cap_ring_quads(ring, flip, split_k_max):
        def add_face(vs, is_carbon):
            ordered = list(reversed(vs)) if flip else list(vs)
            f = bm.faces.new(ordered)
            f.material_index = 1 if is_carbon else 0

        add_face((ring[0], ring[1], ring[21]), True)
        for k in range(1, 10):
            add_face((ring[k], ring[k + 1], ring[22 - (k + 1)], ring[22 - k]), k < split_k_max)
        add_face((ring[10], ring[11], ring[12]), False)

    # Rear transom: k < 3 (below z=0.44) is diffuser black; k >= 3 (z=0.44..0.77) is crisp WHITE rear fascia!
    cap_ring_quads(rings[0], flip=True, split_k_max=3)
    # Front nose cap: k < 6 (z < 0.445) is matte-black front intake wall; k >= 6 is crisp white nose edge!
    cap_ring_quads(rings[-1], flip=False, split_k_max=6)

    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)

    sharp_ring_indices = {1, 4, 7, 9, 13, 15, 18, 21}
    vert_k = {}
    for r in rings:
        for k, v in enumerate(r):
            vert_k[v] = k
    for e in bm.edges:
        k0 = vert_k.get(e.verts[0], -1)
        k1 = vert_k.get(e.verts[1], -1)
        if k0 == k1 and k0 in sharp_ring_indices:
            e.smooth = False
        if abs(e.verts[0].co.y - Y_REAR) < 1e-4 and abs(e.verts[1].co.y - Y_REAR) < 1e-4:
            e.smooth = False
        if abs(e.verts[0].co.y - Y_FRONT) < 1e-4 and abs(e.verts[1].co.y - Y_FRONT) < 1e-4:
            e.smooth = False

    mesh = bpy.data.meshes.new("Paint_Body_Mesh")
    bm.to_mesh(mesh)
    bm.free()

    body_obj = bpy.data.objects.new("Paint_Body", mesh)
    link_obj(body_obj)
    body_obj.data.materials.append(mats["paint"])
    body_obj.data.materials.append(mats["carbon"])

    # --- Exact Boolean Cutouts ---
    cutters = []
    box_faces = [
        (0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1),
        (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0),
    ]

    def make_cyl_cutter(name, x_center, y_center, z_center, radius, depth):
        bm_c = bmesh.new()
        bmesh.ops.create_cone(
            bm_c, cap_ends=True, cap_tris=False, segments=64,
            radius1=radius, radius2=radius, depth=depth
        )
        bmesh.ops.rotate(bm_c, verts=bm_c.verts, cent=(0, 0, 0), matrix=Matrix.Rotation(math.pi * 0.5, 3, 'Y'))
        bmesh.ops.translate(bm_c, verts=bm_c.verts, vec=(x_center, y_center, z_center))
        m_c = bpy.data.meshes.new(name + "_Mesh")
        bm_c.to_mesh(m_c)
        bm_c.free()
        o_c = bpy.data.objects.new(name, m_c)
        link_obj(o_c)
        o_c.data.materials.append(mats["carbon"])
        return o_c

    for nm, xc, yc, zc, rad, dep in [
        ("Cut_Arch_FL", -0.84, WF_Y, WF_R, WF_R + 0.032, 0.56),
        ("Cut_Arch_FR",  0.84, WF_Y, WF_R, WF_R + 0.032, 0.56),
        ("Cut_Arch_RL", -0.86, WR_Y, WR_R, WR_R + 0.034, 0.60),
        ("Cut_Arch_RR",  0.86, WR_Y, WR_R, WR_R + 0.034, 0.60),
    ]:
        cutters.append(make_cyl_cutter(nm, xc, yc, zc, rad, dep))

    # Front sleek angled trapezoidal intake recessed beneath overhanging white nose!
    bm_fi = bmesh.new()
    v_fi = [
        bm_fi.verts.new((-0.64, 2.16, 0.155)),
        bm_fi.verts.new(( 0.64, 2.16, 0.155)),
        bm_fi.verts.new(( 0.58, 2.16, 0.422)),
        bm_fi.verts.new((-0.58, 2.16, 0.422)),
        bm_fi.verts.new((-0.54, 1.88, 0.168)),
        bm_fi.verts.new(( 0.54, 1.88, 0.168)),
        bm_fi.verts.new(( 0.49, 1.88, 0.398)),
        bm_fi.verts.new((-0.49, 1.88, 0.398)),
    ]
    for fidx in box_faces:
        bm_fi.faces.new([v_fi[i] for i in fidx])
    bmesh.ops.recalc_face_normals(bm_fi, faces=bm_fi.faces)
    m_fi = bpy.data.meshes.new("Cut_FrontIntake_Mesh")
    bm_fi.to_mesh(m_fi)
    bm_fi.free()
    o_fi = bpy.data.objects.new("Cut_FrontIntake", m_fi)
    link_obj(o_fi)
    o_fi.data.materials.append(mats["carbon"])
    cutters.append(o_fi)

    # Rear diffuser & 4-thruster bay cavity
    bm_rd = bmesh.new()
    v_rd = [
        bm_rd.verts.new((-0.66, -2.16, 0.14)),
        bm_rd.verts.new(( 0.66, -2.16, 0.14)),
        bm_rd.verts.new(( 0.62, -2.16, 0.432)),
        bm_rd.verts.new((-0.62, -2.16, 0.432)),
        bm_rd.verts.new((-0.58, -1.86, 0.18)),
        bm_rd.verts.new(( 0.58, -1.86, 0.18)),
        bm_rd.verts.new(( 0.54, -1.86, 0.422)),
        bm_rd.verts.new((-0.54, -1.86, 0.422)),
    ]
    for fidx in box_faces:
        bm_rd.faces.new([v_rd[i] for i in fidx])
    bmesh.ops.recalc_face_normals(bm_rd, faces=bm_rd.faces)
    m_rd = bpy.data.meshes.new("Cut_RearDiffuser_Mesh")
    bm_rd.to_mesh(m_rd)
    bm_rd.free()
    o_rd = bpy.data.objects.new("Cut_RearDiffuser", m_rd)
    link_obj(o_rd)
    o_rd.data.materials.append(mats["carbon"])
    cutters.append(o_rd)

    # Full-width recessed rear taillight slot
    bm_tl = bmesh.new()
    bmesh.ops.create_cube(bm_tl, size=1.0)
    bmesh.ops.scale(bm_tl, verts=bm_tl.verts, vec=(1.62, 0.14, 0.062))
    bmesh.ops.translate(bm_tl, verts=bm_tl.verts, vec=(0.0, -2.075, 0.698))
    m_tl = bpy.data.meshes.new("Cut_TailSlot_Mesh")
    bm_tl.to_mesh(m_tl)
    bm_tl.free()
    o_tl = bpy.data.objects.new("Cut_TailSlot", m_tl)
    link_obj(o_tl)
    o_tl.data.materials.append(mats["carbon"])
    cutters.append(o_tl)

    for cut in cutters:
        bm_mod = body_obj.modifiers.new(name=f"Bool_{cut.name}", type="BOOLEAN")
        bm_mod.operation = "DIFFERENCE"
        bm_mod.solver = "EXACT"
        bm_mod.object = cut
    apply_modifiers(body_obj)

    for cut in cutters:
        bpy.data.objects.remove(cut, do_unlink=True)

    # Separate Paint vs Carbon faces cleanly
    bpy.context.view_layer.objects.active = body_obj
    body_obj.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")

    for poly in body_obj.data.polygons:
        poly.select = (poly.material_index == 1)

    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.separate(type="SELECTED")
    bpy.ops.object.mode_set(mode="OBJECT")

    carbon_obj = None
    for obj in list(bpy.context.selected_objects):
        if obj != body_obj:
            carbon_obj = obj
            break

    body_obj.data.materials.clear()
    body_obj.data.materials.append(mats["paint"])
    set_smooth_with_sharp_edges(body_obj, angle_deg=31.0)
    apply_modifiers(body_obj)

    if carbon_obj is not None:
        carbon_obj.name = "Carbon_LowerAero"
        carbon_obj.data.materials.clear()
        carbon_obj.data.materials.append(mats["carbon"])
        set_smooth_with_sharp_edges(carbon_obj, angle_deg=34.0)
        apply_modifiers(carbon_obj)

    for o in bpy.context.selected_objects:
        o.select_set(False)

    return body_obj, carbon_obj


# ---------------------------------------------------------------------------
# 2. Class-A C1 Smooth Bronze Canopy + Surface-Conformal Painted Arches & Pillars
# ---------------------------------------------------------------------------
def build_canopy_and_pillars(mats):
    n_y = 72
    n_u = 40
    y_min, y_max = -1.86, 0.98

    bm_g = bmesh.new()
    grid_g = []
    for i in range(n_y):
        y = y_min + (y_max - y_min) * (i / (n_y - 1))
        row = []
        for j in range(n_u):
            u = -1.0 + 2.0 * (j / (n_u - 1))
            row.append(bm_g.verts.new(canopy_surface_point(y, u)))
        grid_g.append(row)
    for i in range(n_y - 1):
        for j in range(n_u - 1):
            bm_g.faces.new((grid_g[i][j], grid_g[i][j + 1], grid_g[i + 1][j + 1], grid_g[i + 1][j]))
    bmesh.ops.recalc_face_normals(bm_g, faces=bm_g.faces)
    m_g = bpy.data.meshes.new("Glass_Canopy_Mesh")
    bm_g.to_mesh(m_g)
    bm_g.free()
    glass_obj = bpy.data.objects.new("Glass_Canopy", m_g)
    link_obj(glass_obj)
    glass_obj.data.materials.append(mats["glass"])
    for p in glass_obj.data.polygons:
        p.use_smooth = True

    def build_conformal_ribbon(name, mat, y_vals, u_in_fn, u_out_fn, offset_out=0.004, thickness=0.014):
        bm_r = bmesh.new()
        n_w = 6
        top_grid, bot_grid = [], []
        for y in y_vals:
            u0 = u_in_fn(y)
            u1 = u_out_fn(y)
            row_t, row_b = [], []
            for j in range(n_w):
                u = u0 + (u1 - u0) * (j / (n_w - 1))
                p = canopy_surface_point(y, u)
                n = canopy_surface_normal(y, u)
                row_t.append(bm_r.verts.new(p + n * offset_out))
                row_b.append(bm_r.verts.new(p - n * thickness))
            top_grid.append(row_t)
            bot_grid.append(row_b)

        ny = len(y_vals)
        for i in range(ny - 1):
            for j in range(n_w - 1):
                bm_r.faces.new((top_grid[i][j], top_grid[i][j + 1], top_grid[i + 1][j + 1], top_grid[i + 1][j]))
                bm_r.faces.new((bot_grid[i][j + 1], bot_grid[i][j], bot_grid[i + 1][j], bot_grid[i + 1][j + 1]))
            bm_r.faces.new((top_grid[i][0], top_grid[i + 1][0], bot_grid[i + 1][0], bot_grid[i][0]))
            bm_r.faces.new((top_grid[i][-1], bot_grid[i][-1], bot_grid[i + 1][-1], top_grid[i + 1][-1]))
        for j in range(n_w - 1):
            bm_r.faces.new((top_grid[0][j + 1], top_grid[0][j], bot_grid[0][j], bot_grid[0][j + 1]))
            bm_r.faces.new((top_grid[-1][j], top_grid[-1][j + 1], bot_grid[-1][j + 1], bot_grid[-1][j]))

        bmesh.ops.recalc_face_normals(bm_r, faces=bm_r.faces)
        m_r = bpy.data.meshes.new(name + "_Mesh")
        bm_r.to_mesh(m_r)
        bm_r.free()
        o_r = bpy.data.objects.new(name, m_r)
        link_obj(o_r)
        o_r.data.materials.append(mat)
        set_smooth_with_sharp_edges(o_r, angle_deg=38.0)
        apply_modifiers(o_r)
        return o_r

    extra_objs = []
    y_rail = [-1.84 + (0.94 - (-1.84)) * (i / 64.0) for i in range(65)]
    u_in_pts = [
        (-1.84, 0.62), (-1.20, 0.66), (-0.50, 0.70),
        ( 0.20, 0.715), ( 0.65, 0.76), ( 0.94, 0.85),
    ]
    u_out_pts = [
        (-1.84, 1.00), (-1.10, 1.00), (-0.78, 0.99),
        (-0.50, 0.805), ( 0.20, 0.795), ( 0.65, 0.845), ( 0.94, 0.97),
    ]

    for side in (-1.0, 1.0):
        u_in_fn = lambda y, s=side: s * eval_pchip(y, u_in_pts)
        u_out_fn = lambda y, s=side: s * eval_pchip(y, u_out_pts)
        if side > 0:
            extra_objs.append(build_conformal_ribbon(
                "Paint_RoofArch_R", mats["paint"], y_rail, u_in_fn, u_out_fn, offset_out=0.0045, thickness=0.015
            ))
        else:
            extra_objs.append(build_conformal_ribbon(
                "Paint_RoofArch_L", mats["paint"], y_rail, u_out_fn, u_in_fn, offset_out=0.0045, thickness=0.015
            ))

        # Flush dark A-pillar & B-pillar mullions hugging the exact C1 glass surface
        for p_nm, y_top_c, y_bot_c, width_y in [
            ("APillarMullion",  0.34,  0.58, 0.052),
            ("BPillarMullion", -0.34, -0.22, 0.064),
        ]:
            bm_p = bmesh.new()
            u_steps, v_steps = 14, 3
            grid_p = []
            for iu in range(u_steps):
                tu = iu / (u_steps - 1)
                u_val = side * (0.78 + 0.22 * tu)
                yc = y_top_c + (y_bot_c - y_top_c) * tu
                row_p = []
                for iv in range(v_steps):
                    yv = yc + (iv - 1) * (width_y * 0.5)
                    pt = canopy_surface_point(yv, u_val)
                    nm = canopy_surface_normal(yv, u_val)
                    row_p.append(bm_p.verts.new(pt + nm * 0.003))
                grid_p.append(row_p)
            for iu in range(u_steps - 1):
                for iv in range(v_steps - 1):
                    if side > 0:
                        bm_p.faces.new((grid_p[iu][iv], grid_p[iu][iv + 1], grid_p[iu + 1][iv + 1], grid_p[iu + 1][iv]))
                    else:
                        bm_p.faces.new((grid_p[iu][iv + 1], grid_p[iu][iv], grid_p[iu + 1][iv], grid_p[iu + 1][iv + 1]))
            bmesh.ops.recalc_face_normals(bm_p, faces=bm_p.faces)
            m_p = bpy.data.meshes.new(f"Carbon_{p_nm}_{'R' if side > 0 else 'L'}_Mesh")
            bm_p.to_mesh(m_p)
            bm_p.free()
            o_p = bpy.data.objects.new(f"Carbon_{p_nm}_{'R' if side > 0 else 'L'}", m_p)
            link_obj(o_p)
            o_p.data.materials.append(mats["carbon"])
            extra_objs.append(o_p)

    return glass_obj, extra_objs


# ---------------------------------------------------------------------------
# 3. Front Fascia Details: Sleek Flush Splitter, Plate, Crisp Corner Headlights
# ---------------------------------------------------------------------------
def build_front_details(mats):
    objs = []

    # Sleek matte-black lower front chin lip tucked neatly beneath nose
    bm = bmesh.new()
    v = [
        bm.verts.new((-0.65, 2.095, 0.135)),
        bm.verts.new(( 0.65, 2.095, 0.135)),
        bm.verts.new(( 0.63, 2.095, 0.162)),
        bm.verts.new((-0.63, 2.095, 0.162)),
        bm.verts.new((-0.73, 1.78,  0.125)),
        bm.verts.new(( 0.73, 1.78,  0.125)),
        bm.verts.new(( 0.71, 1.78,  0.158)),
        bm.verts.new((-0.71, 1.78,  0.158)),
    ]
    for fidx in [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]:
        bm.faces.new([v[i] for i in fidx])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bmesh.ops.bevel(bm, geom=bm.edges[:], offset=0.005, segments=2, affect='EDGES')
    m = bpy.data.meshes.new("Carbon_FrontSplitter_Mesh")
    bm.to_mesh(m)
    bm.free()
    o = bpy.data.objects.new("Carbon_FrontSplitter", m)
    link_obj(o)
    o.data.materials.append(mats["carbon"])
    objs.append(o)

    # Recessed front license plate
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, verts=bm.verts, vec=(0.42, 0.016, 0.110))
    bmesh.ops.rotate(bm, verts=bm.verts, cent=(0, 0, 0), matrix=Matrix.Rotation(math.radians(8.0), 3, 'X'))
    bmesh.ops.translate(bm, verts=bm.verts, vec=(0.0, 1.99, 0.285))
    m = bpy.data.meshes.new("Plate_Front_Mesh")
    bm.to_mesh(m)
    bm.free()
    o = bpy.data.objects.new("Plate_Front", m)
    link_obj(o)
    o.data.materials.append(mats["plate"])
    objs.append(o)

    # Crisp triangular corner headlight recesses & LED DRL blades along front nose facets (wireframe 11)
    for side in (-1.0, 1.0):
        def corner_pt(y, frac_ridge=0.35, push=0.008):
            prof = body_profile_curves(y)
            sx, sz = prof[7]
            rx, rz = prof[9]
            x = sx + (rx - sx) * frac_ridge
            z = sz + (rz - sz) * frac_ridge
            return Vector((side * (x + push), y, z + push))

        bm_b = bmesh.new()
        p0 = corner_pt(2.060, 0.16, 0.006)
        p1 = corner_pt(1.880, 0.08, 0.006)
        p2 = corner_pt(1.845, 0.68, 0.006)
        n_in = Vector((-side * 0.014, -0.008, -0.016))
        vs = [
            bm_b.verts.new(p0), bm_b.verts.new(p1), bm_b.verts.new(p2),
            bm_b.verts.new(p0 + n_in), bm_b.verts.new(p1 + n_in), bm_b.verts.new(p2 + n_in),
        ]
        bm_b.faces.new((vs[0], vs[1], vs[2]))
        bm_b.faces.new((vs[5], vs[4], vs[3]))
        bm_b.faces.new((vs[0], vs[3], vs[4], vs[1]))
        bm_b.faces.new((vs[1], vs[4], vs[5], vs[2]))
        bm_b.faces.new((vs[2], vs[5], vs[3], vs[0]))
        bmesh.ops.recalc_face_normals(bm_b, faces=bm_b.faces)
        m_b = bpy.data.meshes.new(f"Carbon_HeadlightPocket_{'R' if side > 0 else 'L'}_Mesh")
        bm_b.to_mesh(m_b)
        bm_b.free()
        o_b = bpy.data.objects.new(f"Carbon_HeadlightPocket_{'R' if side > 0 else 'L'}", m_b)
        link_obj(o_b)
        o_b.data.materials.append(mats["carbon"])
        objs.append(o_b)

        bm_l = bmesh.new()
        l0 = corner_pt(2.052, 0.18, 0.010)
        l1 = corner_pt(1.895, 0.14, 0.010)
        l2 = corner_pt(1.878, 0.38, 0.010)
        l3 = corner_pt(2.032, 0.36, 0.010)
        n_t = Vector((-side * 0.008, -0.005, -0.008))
        vl = [
            bm_l.verts.new(l0), bm_l.verts.new(l1), bm_l.verts.new(l2), bm_l.verts.new(l3),
            bm_l.verts.new(l0 + n_t), bm_l.verts.new(l1 + n_t), bm_l.verts.new(l2 + n_t), bm_l.verts.new(l3 + n_t),
        ]
        bm_l.faces.new((vl[0], vl[1], vl[2], vl[3]))
        bm_l.faces.new((vl[7], vl[6], vl[5], vl[4]))
        for a, b in ((0, 1), (1, 2), (2, 3), (3, 0)):
            bm_l.faces.new((vl[a], vl[a + 4], vl[b + 4], vl[b]))
        bmesh.ops.recalc_face_normals(bm_l, faces=bm_l.faces)
        m_l = bpy.data.meshes.new(f"Headlight_LedBlade_{'R' if side > 0 else 'L'}_Mesh")
        bm_l.to_mesh(m_l)
        bm_l.free()
        o_l = bpy.data.objects.new(f"Headlight_LedBlade_{'R' if side > 0 else 'L'}", m_l)
        link_obj(o_l)
        o_l.data.materials.append(mats["headlight"])
        objs.append(o_l)

    return objs


# ---------------------------------------------------------------------------
# 4. Mirrorless Fender Camera Pods + Amber Side Repeater Markers + Door Shut Lines
# ---------------------------------------------------------------------------
def build_fender_cameras_and_seams(mats):
    objs = []
    for side in (-1.0, 1.0):
        # Fender repeater/camera housing
        bm = bmesh.new()
        bmesh.ops.create_cube(bm, size=1.0)
        bmesh.ops.scale(bm, verts=bm.verts, vec=(0.036, 0.190, 0.034))
        bmesh.ops.rotate(bm, verts=bm.verts, cent=(0, 0, 0), matrix=Matrix.Rotation(math.radians(-5.5), 3, 'X'))
        bmesh.ops.translate(bm, verts=bm.verts, vec=(side * 0.922, 0.855, 0.655))
        bmesh.ops.bevel(bm, geom=bm.edges[:], offset=0.005, segments=2, affect='EDGES')
        m = bpy.data.meshes.new(f"Carbon_FenderCamera_{'R' if side > 0 else 'L'}_Mesh")
        bm.to_mesh(m)
        bm.free()
        o = bpy.data.objects.new(f"Carbon_FenderCamera_{'R' if side > 0 else 'L'}", m)
        link_obj(o)
        o.data.materials.append(mats["carbon"])
        objs.append(o)

        # Amber side marker tick
        bm_a = bmesh.new()
        bmesh.ops.create_cube(bm_a, size=1.0)
        bmesh.ops.scale(bm_a, verts=bm_a.verts, vec=(0.022, 0.052, 0.020))
        bmesh.ops.translate(bm_a, verts=bm_a.verts, vec=(side * 0.935, 0.912, 0.651))
        m_a = bpy.data.meshes.new(f"Amber_SideMarker_{'R' if side > 0 else 'L'}_Mesh")
        bm_a.to_mesh(m_a)
        bm_a.free()
        o_a = bpy.data.objects.new(f"Amber_SideMarker_{'R' if side > 0 else 'L'}", m_a)
        link_obj(o_a)
        o_a.data.materials.append(mats["amber"])
        objs.append(o_a)

        # Crisp subtle vertical door shut-lines (matches ref_side.png!)
        for seam_nm, y_top, y_bot in [("DoorSeamFront", 0.72, 0.79), ("DoorSeamRear", -0.22, -0.30)]:
            bm_s = bmesh.new()
            steps = 8
            grid_s = []
            for st in range(steps):
                t = st / (steps - 1)
                ys_cur = y_bot + (y_top - y_bot) * t
                prof = body_profile_curves(ys_cur)
                z_lo, z_hi = prof[4][1], prof[7][1]
                z_cur = z_lo + (z_hi - z_lo) * t
                # Interpolate flank X at z_cur
                w_lo, w_mid_v, w_hi = prof[4][0], prof[6][0], prof[7][0]
                w_cur = w_lo + (w_mid_v - w_lo) * min(1.0, t * 2.0) if t < 0.5 else w_mid_v + (w_hi - w_mid_v) * ((t - 0.5) * 2.0)
                grid_s.append([
                    bm_s.verts.new((side * (w_cur + 0.0025), ys_cur - 0.0035, z_cur)),
                    bm_s.verts.new((side * (w_cur + 0.0025), ys_cur + 0.0035, z_cur)),
                ])
            for st in range(steps - 1):
                if side > 0:
                    bm_s.faces.new((grid_s[st][0], grid_s[st][1], grid_s[st + 1][1], grid_s[st + 1][0]))
                else:
                    bm_s.faces.new((grid_s[st][1], grid_s[st][0], grid_s[st + 1][0], grid_s[st + 1][1]))
            bmesh.ops.recalc_face_normals(bm_s, faces=bm_s.faces)
            m_s = bpy.data.meshes.new(f"Carbon_{seam_nm}_{'R' if side > 0 else 'L'}_Mesh")
            bm_s.to_mesh(m_s)
            bm_s.free()
            o_s = bpy.data.objects.new(f"Carbon_{seam_nm}_{'R' if side > 0 else 'L'}", m_s)
            link_obj(o_s)
            o_s.data.materials.append(mats["carbon"])
            objs.append(o_s)
    return objs


# ---------------------------------------------------------------------------
# 5. Rear Fascia: White Transom, Full-Width Red LED Bar, Tesla T, Plate,
#    Flush Finned Matte-Black Diffuser, 4 Copper Rear Thrusters & 4 Hover Nozzles
# ---------------------------------------------------------------------------
def build_rear_and_thrusters(mats):
    objs = []

    # Full-width dark taillight bezel inside rear slot
    bm_bz = bmesh.new()
    bmesh.ops.create_cube(bm_bz, size=1.0)
    bmesh.ops.scale(bm_bz, verts=bm_bz.verts, vec=(1.62, 0.055, 0.060))
    bmesh.ops.translate(bm_bz, verts=bm_bz.verts, vec=(0.0, -2.055, 0.698))
    m_bz = bpy.data.meshes.new("Carbon_TaillightBezel_Mesh")
    bm_bz.to_mesh(m_bz)
    bm_bz.free()
    o_bz = bpy.data.objects.new("Carbon_TaillightBezel", m_bz)
    link_obj(o_bz)
    o_bz.data.materials.append(mats["carbon"])
    objs.append(o_bz)

    # Full-width razor-thin glowing red horizontal LED light bar
    bm_tl = bmesh.new()
    bmesh.ops.create_cube(bm_tl, size=1.0)
    bmesh.ops.scale(bm_tl, verts=bm_tl.verts, vec=(1.60, 0.028, 0.019))
    bmesh.ops.translate(bm_tl, verts=bm_tl.verts, vec=(0.0, -2.084, 0.702))
    bmesh.ops.bevel(bm_tl, geom=bm_tl.edges[:], offset=0.004, segments=2, affect='EDGES')
    m_tl = bpy.data.meshes.new("Taillight_LedBar_Mesh")
    bm_tl.to_mesh(m_tl)
    bm_tl.free()
    o_tl = bpy.data.objects.new("Taillight_LedBar", m_tl)
    link_obj(o_tl)
    o_tl.data.materials.append(mats["taillight"])
    objs.append(o_tl)

    # Diagonal red rear side reflectors strictly hugging the rising rear skirt seam
    for side in (-1.0, 1.0):
        bm_sr = bmesh.new()
        steps = 8
        grid_sr = []
        for st in range(steps):
            t = st / (steps - 1)
            ys_r = -1.66 + (-2.04 - (-1.66)) * t
            ws_r = eval_pchip(ys_r, P_W_SPLIT)
            zs_r = eval_pchip(ys_r, P_Z_SPLIT)
            grid_sr.append([
                bm_sr.verts.new((side * (ws_r + 0.004), ys_r, zs_r - 0.004)),
                bm_sr.verts.new((side * (ws_r + 0.004), ys_r, zs_r + 0.014)),
            ])
        for st in range(steps - 1):
            if side > 0:
                bm_sr.faces.new((grid_sr[st][0], grid_sr[st][1], grid_sr[st + 1][1], grid_sr[st + 1][0]))
            else:
                bm_sr.faces.new((grid_sr[st][1], grid_sr[st][0], grid_sr[st + 1][0], grid_sr[st + 1][1]))
        bmesh.ops.recalc_face_normals(bm_sr, faces=bm_sr.faces)
        m_sr = bpy.data.meshes.new(f"Taillight_SideReflector_{'R' if side > 0 else 'L'}_Mesh")
        bm_sr.to_mesh(m_sr)
        bm_sr.free()
        o_sr = bpy.data.objects.new(f"Taillight_SideReflector_{'R' if side > 0 else 'L'}", m_sr)
        link_obj(o_sr)
        o_sr.data.materials.append(mats["taillight"])
        objs.append(o_sr)

    # Crisp sculpted WHITE painted rear transom panel spanning between taillight slot (z=0.668)
    # and diffuser brow (z=0.440), slightly proud at y=-2.082 so it renders clean white like ref_rear34.png!
    bm_rp_bg = bmesh.new()
    v_bg = [
        bm_rp_bg.verts.new((-0.68, -2.083, 0.442)),
        bm_rp_bg.verts.new(( 0.68, -2.083, 0.442)),
        bm_rp_bg.verts.new(( 0.835, -2.083, 0.668)),
        bm_rp_bg.verts.new((-0.835, -2.083, 0.668)),
        bm_rp_bg.verts.new((-0.66, -2.040, 0.442)),
        bm_rp_bg.verts.new(( 0.66, -2.040, 0.442)),
        bm_rp_bg.verts.new(( 0.815, -2.040, 0.668)),
        bm_rp_bg.verts.new((-0.815, -2.040, 0.668)),
    ]
    for fidx in [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]:
        bm_rp_bg.faces.new([v_bg[i] for i in fidx])
    bmesh.ops.recalc_face_normals(bm_rp_bg, faces=bm_rp_bg.faces)
    m_bg = bpy.data.meshes.new("Paint_RearPanel_Mesh")
    bm_rp_bg.to_mesh(m_bg)
    bm_rp_bg.free()
    o_bg = bpy.data.objects.new("Paint_RearPanel", m_bg)
    link_obj(o_bg)
    o_bg.data.materials.append(mats["paint"])
    objs.append(o_bg)

    # Stylized 3D Tesla 'T' rear emblem centered on white transom
    bm_em = bmesh.new()
    bmesh.ops.create_cube(bm_em, size=1.0)
    bmesh.ops.scale(bm_em, verts=bm_em.verts, vec=(0.072, 0.014, 0.013))
    bmesh.ops.translate(bm_em, verts=bm_em.verts, vec=(0.0, -2.090, 0.632))
    ret = bmesh.ops.create_cone(
        bm_em, cap_ends=True, cap_tris=False, segments=4,
        radius1=0.004, radius2=0.013, depth=0.052
    )
    bmesh.ops.scale(bm_em, verts=ret["verts"], vec=(1.0, 0.7, 1.0))
    bmesh.ops.translate(bm_em, verts=ret["verts"], vec=(0.0, -2.090, 0.600))
    m_em = bpy.data.meshes.new("Carbon_RearEmblem_Mesh")
    bm_em.to_mesh(m_em)
    bm_em.free()
    o_em = bpy.data.objects.new("Carbon_RearEmblem", m_em)
    link_obj(o_em)
    o_em.data.materials.append(mats["carbon"])
    objs.append(o_em)

    # Rear white license plate centered cleanly on white transom
    bm_rp = bmesh.new()
    bmesh.ops.create_cube(bm_rp, size=1.0)
    bmesh.ops.scale(bm_rp, verts=bm_rp.verts, vec=(0.30, 0.016, 0.142))
    bmesh.ops.rotate(bm_rp, verts=bm_rp.verts, cent=(0, 0, 0), matrix=Matrix.Rotation(math.radians(-4.0), 3, 'X'))
    bmesh.ops.translate(bm_rp, verts=bm_rp.verts, vec=(0.0, -2.090, 0.502))
    m_rp = bpy.data.meshes.new("Plate_Rear_Mesh")
    bm_rp.to_mesh(m_rp)
    bm_rp.free()
    o_rp = bpy.data.objects.new("Plate_Rear", m_rp)
    link_obj(o_rp)
    o_rp.data.materials.append(mats["plate"])
    objs.append(o_rp)

    # Flush matte-black Rear Diffuser floor tray
    bm_df = bmesh.new()
    v_df = [
        bm_df.verts.new((-0.66, -2.055, 0.195)),
        bm_df.verts.new(( 0.66, -2.055, 0.195)),
        bm_df.verts.new(( 0.65, -2.055, 0.225)),
        bm_df.verts.new((-0.65, -2.055, 0.225)),
        bm_df.verts.new((-0.62, -1.78,  0.145)),
        bm_df.verts.new(( 0.62, -1.78,  0.145)),
        bm_df.verts.new(( 0.60, -1.78,  0.180)),
        bm_df.verts.new((-0.60, -1.78,  0.180)),
    ]
    for fidx in [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]:
        bm_df.faces.new([v_df[i] for i in fidx])
    bmesh.ops.recalc_face_normals(bm_df, faces=bm_df.faces)
    m_df = bpy.data.meshes.new("Carbon_RearDiffuser_Mesh")
    bm_df.to_mesh(m_df)
    bm_df.free()
    o_df = bpy.data.objects.new("Carbon_RearDiffuser", m_df)
    link_obj(o_df)
    o_df.data.materials.append(mats["carbon"])
    objs.append(o_df)

    # Upper diffuser brow lip
    bm_br = bmesh.new()
    bmesh.ops.create_cube(bm_br, size=1.0)
    bmesh.ops.scale(bm_br, verts=bm_br.verts, vec=(1.38, 0.12, 0.022))
    bmesh.ops.translate(bm_br, verts=bm_br.verts, vec=(0.0, -2.025, 0.434))
    m_br = bpy.data.meshes.new("Carbon_DiffuserBrow_Mesh")
    bm_br.to_mesh(m_br)
    bm_br.free()
    o_br = bpy.data.objects.new("Carbon_DiffuserBrow", m_br)
    link_obj(o_br)
    o_br.data.materials.append(mats["carbon"])
    objs.append(o_br)

    # 6 Sleek Flush Vertical Diffuser Strake Fins
    for idx, fx in enumerate([-0.55, -0.33, -0.11, 0.11, 0.33, 0.55]):
        bm_f = bmesh.new()
        v = [
            bm_f.verts.new((-0.010, -1.82,  0.155)),
            bm_f.verts.new(( 0.010, -1.82,  0.155)),
            bm_f.verts.new(( 0.010, -2.055, 0.195)),
            bm_f.verts.new((-0.010, -2.055, 0.195)),
            bm_f.verts.new((-0.010, -2.035, 0.345)),
            bm_f.verts.new(( 0.010, -2.035, 0.345)),
            bm_f.verts.new(( 0.010, -1.82,  0.375)),
            bm_f.verts.new((-0.010, -1.82,  0.375)),
        ]
        for fidx in [(0, 1, 2, 3), (7, 6, 5, 4), (0, 3, 4, 7), (1, 6, 5, 2), (3, 2, 5, 4), (0, 7, 6, 1)]:
            bm_f.faces.new([v[i] for i in fidx])
        bmesh.ops.recalc_face_normals(bm_f, faces=bm_f.faces)
        bmesh.ops.translate(bm_f, verts=bm_f.verts, vec=(fx, 0.0, 0.0))
        m_f = bpy.data.meshes.new(f"Carbon_DiffFin_{idx}_Mesh")
        bm_f.to_mesh(m_f)
        bm_f.free()
        o_f = bpy.data.objects.new(f"Carbon_DiffFin_{idx}", m_f)
        link_obj(o_f)
        o_f.data.materials.append(mats["carbon"])
        objs.append(o_f)

    # Metallic Copper Cold-Gas Thruster Nozzles + Dark Deep Bore Cores
    def build_thruster_nozzle(name, loc, rot_euler, outer_r=0.052, inner_r=0.038, length=0.13, add_glow=False):
        bm_n = bmesh.new()
        segs = 32
        profile = [
            (outer_r * 0.85, 0.0),
            (outer_r * 0.96, length * 0.55),
            (outer_r * 1.05, length * 0.95),
            (outer_r * 0.98, length),
            (inner_r * 1.02, length),
            (inner_r * 0.86, length * 0.25),
            (0.002,          length * 0.18),
        ]
        rings_n = []
        for r, z in profile:
            rings_n.append([
                bm_n.verts.new((math.cos(2.0 * math.pi * s / segs) * r, math.sin(2.0 * math.pi * s / segs) * r, z))
                for s in range(segs)
            ])
        for i in range(len(rings_n) - 1):
            for s in range(segs):
                sn = (s + 1) % segs
                bm_n.faces.new((rings_n[i][s], rings_n[i][sn], rings_n[i + 1][sn], rings_n[i + 1][s]))
        bmesh.ops.recalc_face_normals(bm_n, faces=bm_n.faces)
        rot_m = Euler(rot_euler, 'XYZ').to_matrix()
        bmesh.ops.rotate(bm_n, verts=bm_n.verts, cent=(0, 0, 0), matrix=rot_m)
        bmesh.ops.translate(bm_n, verts=bm_n.verts, vec=loc)
        m_n = bpy.data.meshes.new(name + "_Mesh")
        bm_n.to_mesh(m_n)
        bm_n.free()
        o_n = bpy.data.objects.new(name, m_n)
        link_obj(o_n)
        o_n.data.materials.append(mats["copper"])
        set_smooth_with_sharp_edges(o_n, angle_deg=42.0)
        apply_modifiers(o_n)

        if add_glow:
            # Deep matte-black nozzle throat + warm recessed amber igniter ring
            bm_c = bmesh.new()
            bmesh.ops.create_cone(
                bm_c, cap_ends=True, cap_tris=False, segments=24,
                radius1=inner_r * 0.84, radius2=inner_r * 0.84, depth=0.015
            )
            bmesh.ops.translate(bm_c, verts=bm_c.verts, vec=(0, 0, length * 0.50))
            bmesh.ops.rotate(bm_c, verts=bm_c.verts, cent=(0, 0, 0), matrix=rot_m)
            bmesh.ops.translate(bm_c, verts=bm_c.verts, vec=loc)
            m_c = bpy.data.meshes.new(f"Carbon_{name}_Bore_Mesh")
            bm_c.to_mesh(m_c)
            bm_c.free()
            o_c = bpy.data.objects.new(f"Carbon_{name}_Bore", m_c)
            link_obj(o_c)
            o_c.data.materials.append(mats["carbon"])
            objs.append(o_c)

        return o_n

    for idx, tx in enumerate([-0.33, -0.11, 0.11, 0.33]):
        objs.append(build_thruster_nozzle(
            f"Copper_RearThruster_{idx + 1}",
            loc=(tx, -1.92, 0.352),
            rot_euler=(math.radians(90.0), 0.0, 0.0),
            outer_r=0.052, inner_r=0.039, length=0.132, add_glow=True
        ))

    for nm, loc in [
        ("Copper_HoverThruster_FL", (-0.46,  1.72, 0.140)),
        ("Copper_HoverThruster_FR", ( 0.46,  1.72, 0.140)),
        ("Copper_HoverThruster_RL", (-0.48, -1.52, 0.148)),
        ("Copper_HoverThruster_RR", ( 0.48, -1.52, 0.148)),
    ]:
        objs.append(build_thruster_nozzle(
            nm, loc=loc,
            rot_euler=(math.radians(180.0), 0.0, 0.0),
            outer_r=0.044, inner_r=0.033, length=0.048, add_glow=True
        ))

    return objs


# ---------------------------------------------------------------------------
# 6. Recessed Wheel Arch Liners
# ---------------------------------------------------------------------------
def build_wheel_liners(mats):
    objs = []
    specs = [
        ("Carbon_WheelLiner_FL", -0.74, WF_Y, WF_R, WF_R + 0.024, 0.28),
        ("Carbon_WheelLiner_FR",  0.74, WF_Y, WF_R, WF_R + 0.024, 0.28),
        ("Carbon_WheelLiner_RL", -0.75, WR_Y, WR_R, WR_R + 0.026, 0.32),
        ("Carbon_WheelLiner_RR",  0.75, WR_Y, WR_R, WR_R + 0.026, 0.32),
    ]
    for nm, xc, yc, zc, rad, width in specs:
        bm = bmesh.new()
        segs = 36
        rings = []
        for x_off in (-width * 0.5, width * 0.5):
            r = []
            for s in range(segs + 1):
                ang = math.radians(-10.0) + math.radians(200.0) * (s / segs)
                r.append(bm.verts.new((xc + x_off, yc + math.cos(ang) * rad, zc + math.sin(ang) * rad)))
            rings.append(r)
        for s in range(segs):
            bm.faces.new((rings[0][s], rings[0][s + 1], rings[1][s + 1], rings[1][s]))
        in_x = xc + (width * 0.5 if xc < 0 else -width * 0.5)
        vc = bm.verts.new((in_x, yc, zc))
        ring_in = rings[1] if xc < 0 else rings[0]
        for s in range(segs):
            bm.faces.new((ring_in[s], ring_in[s + 1], vc))
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        m = bpy.data.meshes.new(nm + "_Mesh")
        bm.to_mesh(m)
        bm.free()
        o = bpy.data.objects.new(nm, m)
        link_obj(o)
        o.data.materials.append(mats["carbon"])
        objs.append(o)
    return objs


# ---------------------------------------------------------------------------
# 7. Zero-Overlap 5-Twin-Spoke Directional Black / Silver / Copper Aero Wheels
# ---------------------------------------------------------------------------
def build_single_wheel(name_suffix, x_hub, y_hub, z_hub, tire_r, tire_w, side, mats):
    hub = bpy.data.objects.new(f"Wheel_{name_suffix}", None)
    hub.empty_display_type = "PLAIN_AXES"
    hub.location = (x_hub, y_hub, z_hub)
    link_obj(hub)

    rim_r = tire_r * 0.790
    hw = tire_w * 0.5
    segs = 48

    # A. Tire
    bm_t = bmesh.new()
    tire_prof = [
        (-hw * 0.88, rim_r * 0.96),
        (-hw * 0.98, rim_r + (tire_r - rim_r) * 0.35),
        (-hw * 1.00, rim_r + (tire_r - rim_r) * 0.74),
        (-hw * 0.87, tire_r * 0.992),
        (-hw * 0.64, tire_r),
        ( hw * 0.64, tire_r),
        ( hw * 0.87, tire_r * 0.992),
        ( hw * 1.00, rim_r + (tire_r - rim_r) * 0.74),
        ( hw * 0.98, rim_r + (tire_r - rim_r) * 0.35),
        ( hw * 0.88, rim_r * 0.96),
    ]
    rings_t = [
        [bm_t.verts.new((px, math.cos(2.0 * math.pi * s / segs) * pr, math.sin(2.0 * math.pi * s / segs) * pr)) for s in range(segs)]
        for px, pr in tire_prof
    ]
    for i in range(len(rings_t) - 1):
        for s in range(segs):
            sn = (s + 1) % segs
            bm_t.faces.new((rings_t[i][s], rings_t[i][sn], rings_t[i + 1][sn], rings_t[i + 1][s]))
    bmesh.ops.recalc_face_normals(bm_t, faces=bm_t.faces)
    m_t = bpy.data.meshes.new(f"Tire_Wheel_{name_suffix}_Mesh")
    bm_t.to_mesh(m_t)
    bm_t.free()
    o_t = bpy.data.objects.new(f"Tire_Wheel_{name_suffix}", m_t)
    link_obj(o_t, parent=hub)
    o_t.data.materials.append(mats["tire"])
    for p in o_t.data.polygons:
        p.use_smooth = True

    # B. Machined Silver Outer Lip & 5 Split Edge Blades
    bm_r = bmesh.new()
    lip_prof = [
        (side * hw * 0.84, rim_r * 0.915),
        (side * hw * 0.94, rim_r * 0.940),
        (side * hw * 0.95, rim_r * 1.008),
        (side * hw * 0.83, rim_r * 1.008),
        (side * hw * 0.79, rim_r * 0.920),
    ]
    rings_l = [
        [bm_r.verts.new((px, math.cos(2.0 * math.pi * s / segs) * pr, math.sin(2.0 * math.pi * s / segs) * pr)) for s in range(segs)]
        for px, pr in lip_prof
    ]
    for i in range(len(rings_l) - 1):
        for s in range(segs):
            sn = (s + 1) % segs
            bm_r.faces.new((rings_l[i][s], rings_l[i][sn], rings_l[i + 1][sn], rings_l[i + 1][s]))

    for sp in range(5):
        base_ang = sp * (2.0 * math.pi / 5.0)
        for sign_w in (-1.0, 1.0):
            r0, r1 = rim_r * 0.28, rim_r * 0.95
            y_in, y_out = sign_w * 0.023, sign_w * 0.031
            x_a, x_b = side * (hw * 0.79), side * (hw * 0.86)
            v = [
                bm_r.verts.new((x_a, y_in, r0)),
                bm_r.verts.new((x_a, y_in + sign_w * 0.011, r0)),
                bm_r.verts.new((x_a, y_out + sign_w * 0.015, r1)),
                bm_r.verts.new((x_a, y_out, r1)),
                bm_r.verts.new((x_b, y_in, r0)),
                bm_r.verts.new((x_b, y_in + sign_w * 0.011, r0)),
                bm_r.verts.new((x_b, y_out + sign_w * 0.015, r1)),
                bm_r.verts.new((x_b, y_out, r1)),
            ]
            for fidx in [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]:
                bm_r.faces.new([v[i] for i in fidx])
            bmesh.ops.rotate(bm_r, verts=v, cent=(0, 0, 0), matrix=Matrix.Rotation(base_ang, 3, 'X'))

    ret_c = bmesh.ops.create_cone(
        bm_r, cap_ends=True, cap_tris=False, segments=32,
        radius1=0.056, radius2=0.052, depth=0.014
    )
    bmesh.ops.rotate(bm_r, verts=ret_c["verts"], cent=(0, 0, 0), matrix=Matrix.Rotation(side * math.pi * 0.5, 3, 'Y'))
    bmesh.ops.translate(bm_r, verts=ret_c["verts"], vec=(side * (hw * 0.78), 0.0, 0.0))

    bmesh.ops.recalc_face_normals(bm_r, faces=bm_r.faces)
    m_r = bpy.data.meshes.new(f"Rim_Wheel_{name_suffix}_Mesh")
    bm_r.to_mesh(m_r)
    bm_r.free()
    o_r = bpy.data.objects.new(f"Rim_Wheel_{name_suffix}", m_r)
    link_obj(o_r, parent=hub)
    o_r.data.materials.append(mats["rim"])
    set_smooth_with_sharp_edges(o_r, angle_deg=35.0)
    apply_modifiers(o_r)

    # C. Gloss Piano-Black Barrel & 5 Bold Main Spokes
    bm_d = bmesh.new()
    barrel_prof = [
        (-hw * 0.85, rim_r * 0.895),
        ( hw * 0.80, rim_r * 0.895),
        ( hw * 0.80, rim_r * 0.960),
        (-hw * 0.85, rim_r * 0.960),
    ]
    rings_b = [
        [bm_d.verts.new((px, math.cos(2.0 * math.pi * s / segs) * pr, math.sin(2.0 * math.pi * s / segs) * pr)) for s in range(segs)]
        for px, pr in barrel_prof
    ]
    for i in range(len(rings_b) - 1):
        for s in range(segs):
            sn = (s + 1) % segs
            bm_d.faces.new((rings_b[i][s], rings_b[i][sn], rings_b[i + 1][sn], rings_b[i + 1][s]))

    for sp in range(5):
        ang = sp * (2.0 * math.pi / 5.0)
        r0, r1 = rim_r * 0.20, rim_r * 0.94
        x_back, x_front = side * (hw * 0.62), side * (hw * 0.785)
        w0, w1 = 0.022, 0.030
        v = [
            bm_d.verts.new((x_back,  -w0, r0)), bm_d.verts.new((x_back,   w0, r0)),
            bm_d.verts.new((x_back,   w1, r1)), bm_d.verts.new((x_back,  -w1, r1)),
            bm_d.verts.new((x_front, -w0, r0)), bm_d.verts.new((x_front,  w0, r0)),
            bm_d.verts.new((x_front,  w1, r1)), bm_d.verts.new((x_front, -w1, r1)),
        ]
        for fidx in [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]:
            bm_d.faces.new([v[i] for i in fidx])
        bmesh.ops.rotate(bm_d, verts=v, cent=(0, 0, 0), matrix=Matrix.Rotation(ang, 3, 'X'))

    ret_h = bmesh.ops.create_cone(
        bm_d, cap_ends=True, cap_tris=False, segments=32,
        radius1=0.070, radius2=0.062, depth=0.052
    )
    bmesh.ops.rotate(bm_d, verts=ret_h["verts"], cent=(0, 0, 0), matrix=Matrix.Rotation(side * math.pi * 0.5, 3, 'Y'))
    bmesh.ops.translate(bm_d, verts=ret_h["verts"], vec=(side * (hw * 0.58), 0.0, 0.0))

    bmesh.ops.recalc_face_normals(bm_d, faces=bm_d.faces)
    m_d = bpy.data.meshes.new(f"DarkRim_Wheel_{name_suffix}_Mesh")
    bm_d.to_mesh(m_d)
    bm_d.free()
    o_d = bpy.data.objects.new(f"DarkRim_Wheel_{name_suffix}", m_d)
    link_obj(o_d, parent=hub)
    o_d.data.materials.append(mats["dark_rim"])
    set_smooth_with_sharp_edges(o_d, angle_deg=35.0)
    apply_modifiers(o_d)

    # D. Metallic Copper Inner Y-Spokes
    bm_cp = bmesh.new()
    for sp in range(5):
        mid_ang = (sp + 0.5) * (2.0 * math.pi / 5.0)
        for v_off in (-12.0, 12.0):
            ang = mid_ang + math.radians(v_off)
            r0, r1 = rim_r * 0.24, rim_r * 0.89
            x_back, x_front = side * (hw * 0.45), side * (hw * 0.56)
            w0, w1 = 0.011, 0.007
            v = [
                bm_cp.verts.new((x_back,  -w0, r0)), bm_cp.verts.new((x_back,   w0, r0)),
                bm_cp.verts.new((x_back,   w1, r1)), bm_cp.verts.new((x_back,  -w1, r1)),
                bm_cp.verts.new((x_front, -w0, r0)), bm_cp.verts.new((x_front,  w0, r0)),
                bm_cp.verts.new((x_front,  w1, r1)), bm_cp.verts.new((x_front, -w1, r1)),
            ]
            for fidx in [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]:
                bm_cp.faces.new([v[i] for i in fidx])
            bmesh.ops.rotate(bm_cp, verts=v, cent=(0, 0, 0), matrix=Matrix.Rotation(ang, 3, 'X'))
    bmesh.ops.recalc_face_normals(bm_cp, faces=bm_cp.faces)
    m_cp = bpy.data.meshes.new(f"Copper_Wheel_{name_suffix}_Mesh")
    bm_cp.to_mesh(m_cp)
    bm_cp.free()
    o_cp = bpy.data.objects.new(f"Copper_Wheel_{name_suffix}", m_cp)
    link_obj(o_cp, parent=hub)
    o_cp.data.materials.append(mats["copper"])
    set_smooth_with_sharp_edges(o_cp, angle_deg=35.0)
    apply_modifiers(o_cp)

    # E. Steel Rotor
    bm_rt = bmesh.new()
    bmesh.ops.create_cone(
        bm_rt, cap_ends=True, cap_tris=False, segments=32,
        radius1=rim_r * 0.72, radius2=rim_r * 0.72, depth=0.022
    )
    bmesh.ops.rotate(bm_rt, verts=bm_rt.verts, cent=(0, 0, 0), matrix=Matrix.Rotation(math.pi * 0.5, 3, 'Y'))
    bmesh.ops.translate(bm_rt, verts=bm_rt.verts, vec=(side * (hw * 0.14), 0.0, 0.0))
    m_rt = bpy.data.meshes.new(f"Rotor_Wheel_{name_suffix}_Mesh")
    bm_rt.to_mesh(m_rt)
    bm_rt.free()
    o_rt = bpy.data.objects.new(f"Rotor_Wheel_{name_suffix}", m_rt)
    link_obj(o_rt, parent=hub)
    o_rt.data.materials.append(mats["rotor"])

    # F. Red Caliper
    bm_cl = bmesh.new()
    bmesh.ops.create_cube(bm_cl, size=1.0)
    bmesh.ops.scale(bm_cl, verts=bm_cl.verts, vec=(0.064, 0.090, 0.168))
    bmesh.ops.bevel(bm_cl, geom=bm_cl.edges[:], offset=0.012, segments=2, affect='EDGES')
    cal_y_off = -rim_r * 0.52 if y_hub > 0 else rim_r * 0.52
    bmesh.ops.translate(bm_cl, verts=bm_cl.verts, vec=(x_hub + side * (hw * 0.18), y_hub + cal_y_off, z_hub + 0.02))
    m_cl = bpy.data.meshes.new(f"Caliper_Wheel_{name_suffix}_Mesh")
    bm_cl.to_mesh(m_cl)
    bm_cl.free()
    o_cl = bpy.data.objects.new(f"Caliper_Wheel_{name_suffix}", m_cl)
    link_obj(o_cl)
    o_cl.data.materials.append(mats["caliper"])

    return hub


def build_all_wheels(mats):
    return [
        build_single_wheel("FL", -WF_X, WF_Y, WF_R, WF_R, WF_W, -1.0, mats),
        build_single_wheel("FR",  WF_X, WF_Y, WF_R, WF_R, WF_W,  1.0, mats),
        build_single_wheel("RL", -WR_X, WR_Y, WR_R, WR_R, WR_W, -1.0, mats),
        build_single_wheel("RR",  WR_X, WR_Y, WR_R, WR_R, WR_W,  1.0, mats),
    ]


def render_verification_views(render_dir):
    os.makedirs(render_dir, exist_ok=True)
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_EEVEE"
    scene.render.resolution_x = 1280
    scene.render.resolution_y = 720
    scene.render.image_settings.file_format = "PNG"

    world = bpy.data.worlds.new("StudioWorld")
    scene.world = world
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.76, 0.78, 0.82, 1.0)
        bg.inputs["Strength"].default_value = 1.15

    bm_fl = bmesh.new()
    bmesh.ops.create_grid(bm_fl, x_segments=1, y_segments=1, size=30.0)
    m_fl = bpy.data.meshes.new("_TmpStudioFloor_Mesh")
    bm_fl.to_mesh(m_fl)
    bm_fl.free()
    o_fl = bpy.data.objects.new("_TmpStudioFloor", m_fl)
    link_obj(o_fl)
    o_fl.data.materials.append(make_material("_TmpFloorMat", (0.85, 0.86, 0.88), metallic=0.0, roughness=0.55))

    for nm, loc, rot, energy, size in [
        ("_TmpKeyLight",  (-5.0,  5.5, 4.8), (math.radians(52), 0, math.radians(-135)), 1100.0, 4.5),
        ("_TmpFillLight", ( 5.5,  2.5, 3.6), (math.radians(60), 0, math.radians(115)),   650.0, 5.5),
        ("_TmpRimLight",  ( 0.0, -6.0, 4.0), (math.radians(58), 0, 0),                   850.0, 5.0),
    ]:
        ldata = bpy.data.lights.new(nm, type="AREA")
        ldata.energy = energy
        ldata.size = size
        lobj = bpy.data.objects.new(nm, ldata)
        lobj.location = loc
        lobj.rotation_euler = rot
        link_obj(lobj)

    cam_data = bpy.data.cameras.new("_TmpCam")
    cam_data.lens = 50.0
    cam_obj = bpy.data.objects.new("_TmpCam", cam_data)
    link_obj(cam_obj)
    scene.camera = cam_obj

    def look_at(obj, loc, target):
        obj.location = Vector(loc)
        direction = Vector(target) - Vector(loc)
        obj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()

    views = [
        ("blender_front34.png", (-4.8,  4.5, 1.50), (0.0,  0.05, 0.52)),
        ("blender_side.png",    (-7.2,  0.0, 0.72), (0.0,  0.00, 0.52)),
        ("blender_rear34.png",  (-4.6, -4.5, 1.45), (0.0, -0.10, 0.50)),
    ]
    for fname, cloc, ctgt in views:
        look_at(cam_obj, cloc, ctgt)
        scene.render.filepath = os.path.join(render_dir, fname)
        bpy.ops.render.render(write_still=True)


def main():
    render_dir = None
    if "--" in sys.argv:
        extra = sys.argv[sys.argv.index("--") + 1:]
        if "--render-dir" in extra:
            render_dir = extra[extra.index("--render-dir") + 1]

    clear_scene()
    mats = create_materials()

    build_body_shell(mats)
    build_canopy_and_pillars(mats)
    build_front_details(mats)
    build_fender_cameras_and_seams(mats)
    build_rear_and_thrusters(mats)
    build_wheel_liners(mats)
    build_all_wheels(mats)

    total_verts = sum(len(o.data.vertices) for o in bpy.data.objects if o.type == "MESH")
    total_faces = sum(len(o.data.polygons) for o in bpy.data.objects if o.type == "MESH")
    print(f"BUILT NEW TESLA ROADSTER 2026 (v3): objects={len(bpy.data.objects)}, verts={total_verts}, faces={total_faces}")

    os.makedirs(os.path.dirname(BLEND_OUT), exist_ok=True)
    os.makedirs(os.path.dirname(GLB_OUT), exist_ok=True)

    bpy.ops.wm.save_as_mainfile(filepath=BLEND_OUT)
    print(f"SAVED BLEND: {BLEND_OUT}")

    bpy.ops.export_scene.gltf(
        filepath=GLB_OUT,
        export_format="GLB",
        export_yup=True,
        export_apply=True,
        export_materials="EXPORT",
        export_normals=True,
        export_texcoords=True,
    )
    print(f"EXPORTED GLB: {GLB_OUT} ({os.path.getsize(GLB_OUT)} bytes)")

    if render_dir:
        render_verification_views(render_dir)
        print(f"RENDERED VERIFICATION PREVIEWS TO: {render_dir}")


if __name__ == "__main__":
    main()
