"""
Procedural geometry for the city scene (examples/load_city_scene.py): houses, mid-rises and towers with real window
holes, solid blocks, cars and a unit box.

Pure numpy, no py_yapt, so it can be generated and checked outside the app; yapt/city_builder.py uploads the result.

Units are metres, +Y is up. A building stands on y = 0 with its footprint centred on x = z = 0 and its front (the
entrance) facing +Z; its width runs along x, its depth along z.

Walls have a thickness: an outer face, an inner face and reveals (sill, head, jambs) around every window, so a window is
a hole you can look through into the building and out of the other side. Every storey has a floor slab whose underside
is the ceiling of the storey below. A storey is built once and stacked with numpy offsets, so a tall tower stays cheap
to generate.

Meshes are split into parts (one glTF primitive / submesh each), so an instance can give every part its own material:
  facade        outer wall faces, gable ends
  trim          window reveals, cornices, parapets, rooftop units, roof overhangs
  interior      inner wall faces, floor slabs, ceilings, cores
  roof          flat roofs
  roof_pitched  pitched house roofs
  paint, glass, tire   cars
  main          the unit box
"""

import math
import random
from dataclasses import dataclass, field

import numpy as np

UP = np.array([0.0, 1.0, 0.0])

BUILDING_KINDS = ("house", "midrise", "tower", "solid")

# Per archetype defaults, every key can be overridden from the scene config ("archetypes": {kind: {...}}).
#   width / depth   footprint ranges, the variants are spread evenly over them
#   storeys         storey count range
#   lot             (min, max) lot size the layout cuts blocks into for this archetype, see yapt/city_layout.py
#   setback         distance from the street side of the lot
DEFAULT_ARCHETYPES = {
    "house": {
        "variants": 12,
        "width": (7.0, 12.0),
        "depth": (7.0, 11.0),
        "storeys": (2, 4),
        "storey_height": (2.8, 3.2),
        "pitched_roof_chance": 0.65,
        "lot": (10.0, 16.0),
        "setback": (0.5, 2.5),
    },
    "midrise": {
        "variants": 10,
        "width": (12.0, 28.0),
        "depth": (11.0, 22.0),
        "storeys": (5, 12),
        "storey_height": (3.2, 3.6),
        "core_chance": 0.25,
        "lot": (16.0, 32.0),
        "setback": (0.0, 0.8),
    },
    "tower": {
        "variants": 8,
        "width": (18.0, 36.0),
        "depth": (18.0, 34.0),
        "storeys": (16, 55),
        "storey_height": (3.6, 4.0),
        "core_chance": 0.5,
        "max_tiers": 3,
        "lot": (24.0, 46.0),
        "setback": (0.0, 1.0),
    },
    "solid": {
        "variants": 5,
        "width": (14.0, 32.0),
        "depth": (14.0, 28.0),
        "height": (6.0, 22.0),
        "lot": (18.0, 38.0),
        "setback": (0.0, 1.5),
    },
}

# ---------------------------------------------------------------------------
# Mesh building
# ---------------------------------------------------------------------------

@dataclass
class MeshData:
    """Flat shaded, ready to upload: one index range per part, all parts share the vertex arrays."""
    positions: np.ndarray      # (V, 3) float32
    normals: np.ndarray        # (V, 3) float32
    tangents: np.ndarray       # (V, 4) float32
    uvs: np.ndarray            # (V, 2) float32, in metres
    indices: np.ndarray        # (I,) uint32
    parts: list                # [(part name, first index, index count)]

    @property
    def triangle_count(self):
        return len(self.indices) // 3

    @property
    def part_names(self):
        return [p[0] for p in self.parts]


class MeshBuilder:
    """Collects quads (origin, du, dv: corners o, o + du, o + du + dv, o + dv, facing cross(du, dv)) and triangles per
    part. UVs are a planar projection in metres: u along the tangent (du, or the first edge of a triangle), v along
    cross(tangent, normal), which is the bitangent the shaders reconstruct (see block_mesh() in
    examples/load_material_showcase_scene.py)."""

    def __init__(self):
        self._quads = {}
        self._tris = {}

    def quad(self, part, o, du, dv):
        self._quads.setdefault(part, []).append(np.array((o, du, dv), dtype=np.float64).reshape(1, 3, 3))

    def tri(self, part, a, b, c):
        self._tris.setdefault(part, []).append(np.array((a, b, c), dtype=np.float64).reshape(1, 3, 3))

    def box(self, part, mn, mx, skip=(), face_parts=None):
        """Axis aligned box, faces outwards. skip: faces to leave out ("+x", "-y", ...), face_parts: face -> part."""
        x0, y0, z0 = mn
        x1, y1, z1 = mx
        sx, sy, sz = x1 - x0, y1 - y0, z1 - z0
        faces = {
            "+y": ((x0, y1, z1), (sx, 0, 0), (0, 0, -sz)),
            "-y": ((x0, y0, z0), (sx, 0, 0), (0, 0, sz)),
            "+z": ((x0, y0, z1), (sx, 0, 0), (0, sy, 0)),
            "-z": ((x1, y0, z0), (-sx, 0, 0), (0, sy, 0)),
            "+x": ((x1, y0, z1), (0, 0, -sz), (0, sy, 0)),
            "-x": ((x0, y0, z0), (0, 0, sz), (0, sy, 0)),
        }
        face_parts = face_parts or {}
        for face, (o, du, dv) in faces.items():
            if face not in skip:
                self.quad(face_parts.get(face, part), o, du, dv)

    def add(self, other, offsets=((0.0, 0.0, 0.0),)):
        """Appends other's geometry once per offset."""
        offsets = np.asarray(offsets, dtype=np.float64).reshape(-1, 3)
        if len(offsets) == 0:
            return
        for store, other_store, points in ((self._quads, other._quads, 1), (self._tris, other._tris, 3)):
            for part, blocks in other_store.items():
                q = np.concatenate(blocks)
                tiled = np.tile(q, (len(offsets), 1, 1))
                shift = np.repeat(offsets, len(q), axis=0)
                tiled[:, :points, :] += shift[:, None, :]
                store.setdefault(part, []).append(tiled)

    def is_empty(self):
        return not self._quads and not self._tris

    def finalize(self):
        positions, normals, tangents, indices, parts = [], [], [], [], []
        vertex_base = 0
        index_base = 0
        for part in dict.fromkeys(list(self._quads) + list(self._tris)):
            part_indices = []
            if part in self._quads:
                q = np.concatenate(self._quads[part])
                o, du, dv = q[:, 0], q[:, 1], q[:, 2]
                cross = np.cross(du, dv)
                area = np.linalg.norm(cross, axis=1)
                keep = area > 1e-8
                o, du, dv, cross, area = o[keep], du[keep], dv[keep], cross[keep], area[keep]
                count = len(o)
                if count:
                    corners = np.stack([o, o + du, o + du + dv, o + dv], axis=1).reshape(-1, 3)
                    n = cross / area[:, None]
                    t = du / np.linalg.norm(du, axis=1)[:, None]
                    positions.append(corners)
                    normals.append(np.repeat(n, 4, axis=0))
                    tangents.append(np.repeat(t, 4, axis=0))
                    local = (np.arange(count) * 4)[:, None] + np.array([0, 1, 2, 0, 2, 3])
                    part_indices.append(local.reshape(-1) + vertex_base)
                    vertex_base += count * 4
            if part in self._tris:
                tr = np.concatenate(self._tris[part])
                a, b, c = tr[:, 0], tr[:, 1], tr[:, 2]
                cross = np.cross(b - a, c - a)
                area = np.linalg.norm(cross, axis=1)
                keep = area > 1e-8
                tr, cross, area = tr[keep], cross[keep], area[keep]
                count = len(tr)
                if count:
                    n = cross / area[:, None]
                    edge = tr[:, 1] - tr[:, 0]
                    t = edge / np.linalg.norm(edge, axis=1)[:, None]
                    positions.append(tr.reshape(-1, 3))
                    normals.append(np.repeat(n, 3, axis=0))
                    tangents.append(np.repeat(t, 3, axis=0))
                    part_indices.append(np.arange(count * 3) + vertex_base)
                    vertex_base += count * 3
            if part_indices:
                idx = np.concatenate(part_indices)
                indices.append(idx)
                parts.append((part, index_base, len(idx)))
                index_base += len(idx)

        if not positions:
            raise ValueError("empty mesh")
        p = np.concatenate(positions)
        n = np.concatenate(normals)
        t = np.concatenate(tangents)
        bitangent = np.cross(t, n)
        uv = np.stack([np.sum(p * t, axis=1), np.sum(p * bitangent, axis=1)], axis=1)
        tan4 = np.concatenate([t, np.ones((len(t), 1))], axis=1)
        return MeshData(p.astype(np.float32), n.astype(np.float32), tan4.astype(np.float32), uv.astype(np.float32),
                        np.concatenate(indices).astype(np.uint32), parts)

# ---------------------------------------------------------------------------
# Walls with window holes
# ---------------------------------------------------------------------------

SIDES = {
    "front": np.array([0.0, 0.0, 1.0]),
    "back": np.array([0.0, 0.0, -1.0]),
    "right": np.array([1.0, 0.0, 0.0]),
    "left": np.array([-1.0, 0.0, 0.0]),
}

def side_length(side, w, d):
    return w if side in ("front", "back") else d

def side_frame(side, w, d):
    """(outward normal, along-wall axis, origin): wall coordinate x runs from the origin (the left end seen from
    outside, on the outer face, at y = 0) along the axis."""
    n = SIDES[side]
    t = np.cross(UP, n)
    dist = d * 0.5 if side in ("front", "back") else w * 0.5
    return n, t, n * dist - t * side_length(side, w, d) * 0.5

def solid_rects(x_range, y_range, holes):
    """The wall rectangle minus the holes, as (x0, x1, y0, y1) rectangles; vertically adjacent rectangles with the same
    x extent are merged."""
    a, b = x_range
    c, e = y_range
    ys = {c, e}
    for h in holes:
        for y in (h[2], h[3]):
            if c < y < e:
                ys.add(y)
    ys = sorted(ys)
    columns = {}
    for y0, y1 in zip(ys, ys[1:]):
        if y1 - y0 < 1e-6:
            continue
        covered = sorted((max(h[0], a), min(h[1], b)) for h in holes if h[2] <= y0 + 1e-6 and h[3] >= y1 - 1e-6)
        x = a
        spans = []
        for h0, h1 in covered:
            if h0 > x + 1e-6:
                spans.append((x, h0))
            x = max(x, h1)
        if b > x + 1e-6:
            spans.append((x, b))
        for span in spans:
            runs = columns.setdefault(span, [])
            if runs and abs(runs[-1][1] - y0) < 1e-6:
                runs[-1][1] = y1
            else:
                runs.append([y0, y1])
    return [(x0, x1, y0, y1) for (x0, x1), runs in columns.items() for y0, y1 in runs]

def add_wall(mb, side, w, d, y0, y1, thickness, holes, outer="facade", inner="interior", reveal="trim"):
    """One side of a w x d footprint from y0 to y1. The outer face spans the full side, the inner face stops
    thickness short of both ends where it meets the inner faces of the neighbouring walls. holes are
    (x0, x1, y0, y1) in wall coordinates and must stay clear of the wall ends by more than the thickness."""
    n, t, origin = side_frame(side, w, d)
    length = side_length(side, w, d)
    for x0, x1, ya, yb in solid_rects((0.0, length), (y0, y1), holes):
        mb.quad(outer, origin + t * x0 + UP * ya, t * (x1 - x0), UP * (yb - ya))
    inner_origin = origin - n * thickness
    for x0, x1, ya, yb in solid_rects((thickness, length - thickness), (y0, y1), holes):
        mb.quad(inner, inner_origin + t * x1 + UP * ya, -t * (x1 - x0), UP * (yb - ya))
    depth = -n * thickness
    for x0, x1, ya, yb in holes:
        width, height = x1 - x0, yb - ya
        mb.quad(reveal, origin + t * x0 + UP * ya, t * width, depth)                    # sill, faces up
        mb.quad(reveal, origin + t * x1 + UP * yb, -t * width, depth)                   # head, faces down
        mb.quad(reveal, origin + t * x0 + UP * ya, depth, UP * height)                  # jamb, faces +t
        mb.quad(reveal, origin + t * x1 + depth + UP * ya, -depth, UP * height)         # jamb, faces -t

def window_holes(length, thickness, spec):
    """A row of evenly spaced windows. spec: bay (target window pitch), frac (window width / bay), sill and top
    (relative to the storey floor), optional end_margin."""
    margin = thickness + spec.get("end_margin", 0.5)
    usable = length - 2.0 * margin
    if usable < 0.8:
        return []
    count = max(1, int(usable / spec["bay"]))
    bay = usable / count
    width = bay * spec["frac"]
    if width < 0.45:
        return []
    return [(margin + (i + 0.5) * bay - width * 0.5, margin + (i + 0.5) * bay + width * 0.5, spec["sill"], spec["top"])
            for i in range(count)]

@dataclass
class Storey:
    mesh: MeshBuilder
    holes: dict          # side -> [(x0, x1, y0, y1)] relative to the storey floor
    slab: float

def build_storey(w, d, h, thickness, slab, specs, door=None, slab_bottom=True):
    """One storey: four walls from 0 to h with window holes and the floor slab (0..slab) between the walls.
    specs: side -> window spec (or None for a blank wall). door: (width, height) cut into the front wall, replacing
    the window nearest the centre; with slab_bottom=False the slab has no underside (the ground floor)."""
    mb = MeshBuilder()
    holes = {}
    for side in SIDES:
        spec = specs.get(side)
        holes[side] = window_holes(side_length(side, w, d), thickness, spec) if spec else []
    if door is not None:
        door_w, door_h = door
        front = holes["front"]
        centre = w * 0.5
        top = min(slab + door_h, h - 0.25)
        if front:
            i = min(range(len(front)), key=lambda k: abs((front[k][0] + front[k][1]) * 0.5 - centre))
            x0, x1, _, y1 = front[i]
            if x1 - x0 < door_w:
                # widen to the door, but keep clear of the neighbouring windows and the wall ends
                lo = front[i - 1][1] + 0.2 if i > 0 else thickness + 0.2
                hi = front[i + 1][0] - 0.2 if i + 1 < len(front) else w - thickness - 0.2
                xc = (x0 + x1) * 0.5
                x0, x1 = max(lo, xc - door_w * 0.5), min(hi, xc + door_w * 0.5)
            front[i] = (x0, x1, slab, max(top, y1))
        else:
            front.append((centre - door_w * 0.5, centre + door_w * 0.5, slab, top))
    for side in SIDES:
        add_wall(mb, side, w, d, 0.0, h, thickness, holes[side])
    inner_w, inner_d = w - 2.0 * thickness, d - 2.0 * thickness
    skip = ("+x", "-x", "+z", "-z") + (() if slab_bottom else ("-y",))
    mb.box("interior", (-inner_w * 0.5, 0.0, -inner_d * 0.5), (inner_w * 0.5, slab, inner_d * 0.5), skip=skip)
    return Storey(mb, holes, slab)

def storey_spots(storey, w, d, thickness, base_y, inset=0.9):
    """Floor spots just inside the windows of a storey: (x, y, z) in building space, y on top of the slab."""
    spots = []
    for side, holes in storey.holes.items():
        n, t, origin = side_frame(side, w, d)
        for x0, x1, y0, _ in holes:
            if y0 - storey.slab < 0.3:   # doors and shop fronts down to the floor
                continue
            p = origin + t * ((x0 + x1) * 0.5) - n * (thickness + inset)
            spots.append((float(p[0]), base_y + storey.slab, float(p[2])))
    return spots

# ---------------------------------------------------------------------------
# Roofs and roof furniture
# ---------------------------------------------------------------------------

def flat_roof(mb, w, d, y, thickness=0.3, parapet=0.0, top="roof"):
    """Roof slab over the full footprint (its underside is the top storey's ceiling) and an optional parapet."""
    mb.box(top, (-w * 0.5, y, -d * 0.5), (w * 0.5, y + thickness, d * 0.5),
           face_parts={"-y": "interior", "+x": "trim", "-x": "trim", "+z": "trim", "-z": "trim"})
    top_y = y + thickness
    if parapet > 0.0:
        pt = 0.3
        mb.box("trim", (-w * 0.5, top_y, d * 0.5 - pt), (w * 0.5, top_y + parapet, d * 0.5), skip=("-y",))
        mb.box("trim", (-w * 0.5, top_y, -d * 0.5), (w * 0.5, top_y + parapet, -d * 0.5 + pt), skip=("-y",))
        mb.box("trim", (-w * 0.5, top_y, -d * 0.5 + pt), (-w * 0.5 + pt, top_y + parapet, d * 0.5 - pt), skip=("-y", "+z", "-z"))
        mb.box("trim", (w * 0.5 - pt, top_y, -d * 0.5 + pt), (w * 0.5, top_y + parapet, d * 0.5 - pt), skip=("-y", "+z", "-z"))
    return top_y

def cornice(mb, w, d, y0, y1, depth):
    """A ledge running around the outside of the walls (only outside, so it never cuts into the rooms)."""
    hw, hd = w * 0.5, d * 0.5
    mb.box("trim", (-hw - depth, y0, hd), (hw + depth, y1, hd + depth), skip=("-z",))
    mb.box("trim", (-hw - depth, y0, -hd - depth), (hw + depth, y1, -hd), skip=("+z",))
    mb.box("trim", (hw, y0, -hd), (hw + depth, y1, hd), skip=("-x", "+z", "-z"))
    mb.box("trim", (-hw - depth, y0, -hd), (-hw, y1, hd), skip=("+x", "+z", "-z"))

def gable_roof(mb, w, d, y, pitch_height, overhang, side_overhang):
    """Ridge along x. y is the eave height (top of the attic floor)."""
    ox = side_overhang
    run = d * 0.5 + overhang
    rise = pitch_height
    for sign in (1.0, -1.0):
        if sign > 0:
            o, du, dv = (-w * 0.5 - ox, y, run), (w + 2 * ox, 0.0, 0.0), (0.0, rise, -run)
        else:
            o, du, dv = (w * 0.5 + ox, y, -run), (-(w + 2 * ox), 0.0, 0.0), (0.0, rise, run)
        o, du, dv = np.array(o), np.array(du), np.array(dv)
        mb.quad("roof_pitched", o, du, dv)
        mb.quad("trim", o + du, -du, dv)   # underside
    # the slope crosses the wall line this much above the eave
    lift = rise * overhang / run
    for sign in (1.0, -1.0):
        # front/back strip between the attic floor and the slope
        if sign > 0:
            mb.quad("facade", (-w * 0.5, y, d * 0.5), (w, 0.0, 0.0), (0.0, lift, 0.0))
        else:
            mb.quad("facade", (w * 0.5, y, -d * 0.5), (-w, 0.0, 0.0), (0.0, lift, 0.0))
        # gable ends
        x = sign * w * 0.5
        if sign < 0:
            mb.quad("facade", (x, y, -d * 0.5), (0.0, 0.0, d), (0.0, lift, 0.0))
            mb.tri("facade", (x, y + lift, -d * 0.5), (x, y + lift, d * 0.5), (x, y + rise, 0.0))
        else:
            mb.quad("facade", (x, y, d * 0.5), (0.0, 0.0, -d), (0.0, lift, 0.0))
            mb.tri("facade", (x, y + lift, d * 0.5), (x, y + lift, -d * 0.5), (x, y + rise, 0.0))
    return y + rise

def rooftop_units(rng, mb, w, d, y, count, margin=1.5, size=(1.5, 4.0), height=(1.0, 2.5), avoid=()):
    """avoid: (cx, cz, sx, sz) rectangles already on the roof."""
    placed = list(avoid)
    count += len(placed)
    for _ in range(count * 4):
        if len(placed) >= count:
            break
        sx, sz = rng.uniform(*size), rng.uniform(*size)
        if sx > w - 2 * margin or sz > d - 2 * margin:
            continue
        cx = rng.uniform(-w * 0.5 + margin + sx * 0.5, w * 0.5 - margin - sx * 0.5)
        cz = rng.uniform(-d * 0.5 + margin + sz * 0.5, d * 0.5 - margin - sz * 0.5)
        if any(abs(cx - px) < (sx + psx) * 0.5 + 0.5 and abs(cz - pz) < (sz + psz) * 0.5 + 0.5 for px, pz, psx, psz in placed):
            continue
        mb.box("trim", (cx - sx * 0.5, y, cz - sz * 0.5), (cx + sx * 0.5, y + rng.uniform(*height), cz + sz * 0.5), skip=("-y",))
        placed.append((cx, cz, sx, sz))

# ---------------------------------------------------------------------------
# Window patterns
# ---------------------------------------------------------------------------

def window_spec(rng, pattern, h, slab):
    """sill / top relative to the storey floor, h is the storey height."""
    if pattern == "punched":
        sill = slab + rng.uniform(0.7, 0.95)
        return {"bay": rng.uniform(2.2, 3.4), "frac": rng.uniform(0.38, 0.58), "sill": sill,
                "top": min(h - 0.35, sill + rng.uniform(1.2, 1.6))}
    if pattern == "tall":
        sill = slab + rng.uniform(0.35, 0.6)
        return {"bay": rng.uniform(2.2, 3.0), "frac": rng.uniform(0.45, 0.62), "sill": sill, "top": h - rng.uniform(0.3, 0.45)}
    if pattern == "ribbon":
        sill = slab + rng.uniform(0.8, 1.0)
        return {"bay": rng.uniform(3.0, 5.0), "frac": rng.uniform(0.84, 0.92), "sill": sill,
                "top": min(h - 0.4, sill + rng.uniform(1.1, 1.5))}
    if pattern == "curtain":
        return {"bay": rng.uniform(1.6, 2.6), "frac": rng.uniform(0.84, 0.92), "sill": slab + rng.uniform(0.15, 0.35),
                "top": h - rng.uniform(0.25, 0.4)}
    if pattern == "grid":
        sill = slab + rng.uniform(0.5, 0.8)
        return {"bay": rng.uniform(1.8, 3.0), "frac": rng.uniform(0.55, 0.72), "sill": sill, "top": h - rng.uniform(0.35, 0.6)}
    if pattern == "shopfront":
        return {"bay": rng.uniform(3.5, 6.0), "frac": rng.uniform(0.72, 0.86), "sill": slab + rng.uniform(0.3, 0.6),
                "top": h - rng.uniform(0.5, 0.9), "end_margin": 0.8}
    raise ValueError(pattern)

def _blank_some(rng, specs, chance, keep=("front",)):
    return {side: (None if side not in keep and rng.random() < chance else spec) for side, spec in specs.items()}

# ---------------------------------------------------------------------------
# Archetypes
# ---------------------------------------------------------------------------

@dataclass
class BuildingVariant:
    name: str
    kind: str
    width: float
    depth: float
    height: float
    mesh: MeshData
    spots: list = field(default_factory=list)   # (x, y, z) floor spots behind windows, building space

def _spread(rng, rng_range, i, count):
    """Stratified sample i of count over the range, so the variants cover it evenly."""
    lo, hi = rng_range
    return lo + (hi - lo) * (i + rng.random()) / count

def _sample_spots(rng, spots, limit=24):
    return rng.sample(spots, limit) if len(spots) > limit else spots

def make_house(rng, cfg, name, w, d):
    th, slab = 0.3, 0.22
    h = rng.uniform(*cfg["storey_height"])
    storeys = rng.randint(*cfg["storeys"])
    spec = window_spec(rng, rng.choice(["punched", "punched", "tall"]), h, slab)
    specs = _blank_some(rng, {side: spec for side in SIDES}, 0.35, keep=("front", "back"))

    mb = MeshBuilder()
    ground = build_storey(w, d, h, th, slab, specs, door=(rng.uniform(1.0, 1.3), rng.uniform(2.1, 2.4)), slab_bottom=False)
    upper = build_storey(w, d, h, th, slab, specs)
    mb.add(ground.mesh)
    mb.add(upper.mesh, [(0.0, i * h, 0.0) for i in range(1, storeys)])
    spots = storey_spots(ground, w, d, th, 0.0)
    for i in range(1, storeys):
        spots += storey_spots(upper, w, d, th, i * h)

    top = storeys * h
    if rng.random() < cfg["pitched_roof_chance"]:
        # attic floor, then the gable roof on top of it
        rt = 0.22
        mb.box("interior", (-w * 0.5, top, -d * 0.5), (w * 0.5, top + rt, d * 0.5), skip=("+y",),
               face_parts={"+x": "trim", "-x": "trim", "+z": "trim", "-z": "trim"})
        eave = top + rt
        rise = d * 0.5 * rng.uniform(0.45, 0.9)
        ridge = gable_roof(mb, w, d, eave, rise, rng.uniform(0.3, 0.7), rng.uniform(0.2, 0.5))
        if rng.random() < 0.6:
            cx = rng.uniform(-w * 0.35, w * 0.35)
            cz = rng.choice([-1.0, 1.0]) * d * rng.uniform(0.1, 0.25)
            mb.box("trim", (cx - 0.35, eave, cz - 0.35), (cx + 0.35, ridge + rng.uniform(0.3, 0.9), cz + 0.35), skip=("-y",))
        height = ridge
    else:
        height = flat_roof(mb, w, d, top, 0.25, rng.choice([0.0, 0.5, 0.9]))
        if rng.random() < 0.4:
            rooftop_units(rng, mb, w, d, height, 1, margin=1.0, size=(1.0, 2.0), height=(0.8, 1.5))
    return BuildingVariant(name, "house", w, d, height, mb.finalize(), _sample_spots(rng, spots))

def make_midrise(rng, cfg, name, w, d):
    th, slab = 0.35, 0.28
    h = rng.uniform(*cfg["storey_height"])
    ground_h = h + rng.uniform(0.6, 1.4)
    storeys = rng.randint(*cfg["storeys"])
    spec = window_spec(rng, rng.choice(["punched", "ribbon", "tall", "grid"]), h, slab)
    specs = _blank_some(rng, {side: spec for side in SIDES}, 0.3, keep=("front", "back"))
    shop = window_spec(rng, "shopfront", ground_h, slab)
    ground_specs = {side: (shop if side == "front" or (specs[side] and rng.random() < 0.5) else specs[side]) for side in SIDES}

    mb = MeshBuilder()
    ground = build_storey(w, d, ground_h, th, slab, ground_specs, door=(rng.uniform(1.6, 2.4), rng.uniform(2.4, 2.8)), slab_bottom=False)
    upper = build_storey(w, d, h, th, slab, specs)
    mb.add(ground.mesh)
    mb.add(upper.mesh, [(0.0, ground_h + i * h, 0.0) for i in range(storeys - 1)])
    spots = storey_spots(ground, w, d, th, 0.0)
    for i in range(storeys - 1):
        spots += storey_spots(upper, w, d, th, ground_h + i * h)

    top = ground_h + (storeys - 1) * h
    if rng.random() < cfg["core_chance"]:
        cw, cd = (w - 2 * th) * rng.uniform(0.2, 0.35), (d - 2 * th) * rng.uniform(0.25, 0.4)
        mb.box("interior", (-cw * 0.5, 0.0, -cd * 0.5), (cw * 0.5, top, cd * 0.5), skip=("+y", "-y"))
    if rng.random() < 0.6:
        cornice(mb, w, d, top - 0.3, top, 0.25)
    height = flat_roof(mb, w, d, top, 0.3, rng.uniform(0.6, 1.2))
    rooftop_units(rng, mb, w, d, height, rng.randint(1, 4))
    if rng.random() < 0.35:   # water tank on legs
        tx, tz = rng.uniform(-w * 0.25, w * 0.25), rng.uniform(-d * 0.25, d * 0.25)
        legs = rng.uniform(1.5, 3.0)
        for lx in (-1.0, 1.0):
            for lz in (-1.0, 1.0):
                mb.box("trim", (tx + lx * 1.2 - 0.12, height, tz + lz * 1.2 - 0.12), (tx + lx * 1.2 + 0.12, height + legs, tz + lz * 1.2 + 0.12), skip=("-y", "+y"))
        mb.box("roof", (tx - 1.6, height + legs, tz - 1.6), (tx + 1.6, height + legs + rng.uniform(2.5, 4.0), tz + 1.6))
        height += legs + 2.5
    return BuildingVariant(name, "midrise", w, d, height, mb.finalize(), _sample_spots(rng, spots))

def make_tower(rng, cfg, name, w, d):
    th, slab = 0.35, 0.3
    h = rng.uniform(*cfg["storey_height"])
    lobby_h = h + rng.uniform(1.2, 2.2)
    storeys = rng.randint(*cfg["storeys"])
    pattern = rng.choice(["curtain", "curtain", "grid", "ribbon"])
    spec = window_spec(rng, pattern, h, slab)

    # setback tiers: each one narrower than the one below, at least ~6 storeys each
    tier_count = min(rng.randint(1, cfg["max_tiers"]), max(1, storeys // 6))
    if tier_count > 1:
        weights = sorted((rng.uniform(1.0, 2.5) for _ in range(tier_count)), reverse=True)
        counts = [max(4, int(round(storeys * wt / sum(weights)))) for wt in weights]
    else:
        counts = [storeys]
    tiers = []
    tw, td = w, d
    for i, count in enumerate(counts):
        if i > 0:
            inset_x, inset_z = rng.uniform(1.5, 4.5), rng.uniform(1.5, 4.5)
            if tw - 2 * inset_x < 10.0 or td - 2 * inset_z < 10.0:
                tiers[-1] = (tiers[-1][0], tiers[-1][1], tiers[-1][2] + count)
                continue
            tw, td = tw - 2 * inset_x, td - 2 * inset_z
        tiers.append((tw, td, count))

    mb = MeshBuilder()
    spots = []
    y = 0.0
    for i, (tw, td, count) in enumerate(tiers):
        tier_spec = spec if i == 0 or rng.random() < 0.6 else window_spec(rng, pattern, h, slab)
        specs = {side: tier_spec for side in SIDES}
        if i == 0:
            lobby = build_storey(tw, td, lobby_h, th, slab, {side: window_spec(rng, "shopfront", lobby_h, slab) for side in SIDES},
                                 door=(rng.uniform(2.0, 3.0), rng.uniform(2.6, 3.2)), slab_bottom=False)
            mb.add(lobby.mesh)
            spots += storey_spots(lobby, tw, td, th, 0.0)
            y += lobby_h
            count -= 1
        upper = build_storey(tw, td, h, th, slab, specs)
        mb.add(upper.mesh, [(0.0, y + k * h, 0.0) for k in range(count)])
        for k in range(0, count, max(1, count // 6)):
            spots += storey_spots(upper, tw, td, th, y + k * h)
        y += count * h
        last = i == len(tiers) - 1
        y = flat_roof(mb, tw, td, y, 0.4, rng.uniform(1.0, 1.4) if (last or rng.random() < 0.7) else 0.0)

    top_w, top_d = tiers[-1][0], tiers[-1][1]
    walls_top = y - 0.4
    if rng.random() < cfg["core_chance"]:
        cw = min(top_w, top_d) * rng.uniform(0.25, 0.4)
        cd = min(top_w, top_d) * rng.uniform(0.25, 0.4)
        mb.box("interior", (-cw * 0.5, 0.0, -cd * 0.5), (cw * 0.5, walls_top, cd * 0.5), skip=("+y", "-y"))
    # penthouse / plant room, rooftop units, antenna
    pw, pd = top_w * rng.uniform(0.3, 0.55), top_d * rng.uniform(0.3, 0.55)
    ph = rng.uniform(3.0, 6.0)
    mb.box("facade", (-pw * 0.5, y, -pd * 0.5), (pw * 0.5, y + ph, pd * 0.5), skip=("-y",), face_parts={"+y": "roof"})
    rooftop_units(rng, mb, top_w, top_d, y, rng.randint(1, 3), avoid=[(0.0, 0.0, pw, pd)])
    height = y + ph
    if rng.random() < 0.45:
        mast = rng.uniform(8.0, 30.0)
        mb.box("trim", (-0.25, y + ph, -0.25), (0.25, y + ph + mast, 0.25), skip=("-y",))
        height += mast
    return BuildingVariant(name, "tower", w, d, height, mb.finalize(), _sample_spots(rng, spots, 32))

def make_solid(rng, cfg, name, w, d):
    """No openings at all: a warehouse or parking structure, a pure occluder."""
    height = rng.uniform(*cfg["height"])
    mb = MeshBuilder()
    mb.box("facade", (-w * 0.5, 0.0, -d * 0.5), (w * 0.5, height, d * 0.5), skip=("-y",), face_parts={"+y": "roof"})
    style = rng.choice(["bands", "pilasters", "plain"])
    if style == "bands":
        level = rng.uniform(2.8, 3.5)
        y = level
        while y < height - 0.8:
            mb.box("trim", (-w * 0.5 - 0.15, y - 0.35, -d * 0.5 - 0.15), (w * 0.5 + 0.15, y, d * 0.5 + 0.15))
            y += level
    elif style == "pilasters":
        spacing = rng.uniform(4.0, 7.0)
        for side_len, along_x in ((w, True), (d, False)):
            count = max(1, int(side_len / spacing))
            # the corner pilasters belong to the x sides only, so no two boxes share a face
            for i in (range(count + 1) if along_x else range(1, count)):
                p = -side_len * 0.5 + side_len * i / count
                for s in (-1.0, 1.0):
                    if along_x:
                        cx, cz, sx, sz = p, s * d * 0.5, 0.5, 0.3
                    else:
                        cx, cz, sx, sz = s * w * 0.5, p, 0.3, 0.5
                    mb.box("trim", (cx - sx, 0.0, cz - sz), (cx + sx, height, cz + sz), skip=("-y",))
    mb.box("trim", (-w * 0.5 - 0.2, height, -d * 0.5 - 0.2), (w * 0.5 + 0.2, height + 0.6, d * 0.5 + 0.2), skip=("-y",))
    rooftop_units(rng, mb, w, d, height + 0.6, rng.randint(0, 4))
    return BuildingVariant(name, "solid", w, d, height + 0.6, mb.finalize())

GENERATORS = {"house": make_house, "midrise": make_midrise, "tower": make_tower, "solid": make_solid}

def archetype_config(cfg, kind):
    merged = dict(DEFAULT_ARCHETYPES[kind])
    merged.update(cfg.get("archetypes", {}).get(kind, {}))
    return merged

# ---------------------------------------------------------------------------
# Cars and the unit box
# ---------------------------------------------------------------------------

@dataclass
class PropVariant:
    name: str
    length: float
    width: float
    height: float
    mesh: MeshData

def make_car(rng, name):
    """Front faces +z, parts: paint, glass, tire."""
    style = rng.choice(["sedan", "sedan", "hatch", "van", "pickup"])
    length = {"sedan": (4.3, 4.9), "hatch": (3.7, 4.2), "van": (4.8, 5.4), "pickup": (5.0, 5.6)}[style]
    length = rng.uniform(*length)
    width = rng.uniform(1.72, 1.95)
    wheel = rng.uniform(0.3, 0.36)
    body_y0 = wheel * 0.75
    body_y1 = body_y0 + rng.uniform(0.6, 0.8)
    mb = MeshBuilder()
    mb.box("paint", (-width * 0.5, body_y0, -length * 0.5), (width * 0.5, body_y1, length * 0.5), skip=("-y",))
    cabin_w = width * 0.92
    if style == "van":
        c0, c1, ch = -length * 0.5 + 0.15, length * 0.5 - 0.9, rng.uniform(0.9, 1.1)
    elif style == "pickup":
        c0, c1, ch = length * 0.5 - 2.6, length * 0.5 - 1.3, rng.uniform(0.65, 0.75)
    elif style == "hatch":
        c0, c1, ch = -length * 0.5 + 0.2, length * 0.5 - 1.2, rng.uniform(0.6, 0.7)
    else:
        c0, c1, ch = -length * 0.5 + 0.9, length * 0.5 - 1.4, rng.uniform(0.55, 0.65)
    mb.box("glass", (-cabin_w * 0.5, body_y1, c0), (cabin_w * 0.5, body_y1 + ch, c1), skip=("-y",), face_parts={"+y": "paint"})
    axle = length * 0.5 - wheel - 0.45
    for x in (-1.0, 1.0):
        for z in (-axle, axle):
            mb.box("tire", (x * width * 0.5 - 0.12, 0.0, z - wheel), (x * width * 0.5 + 0.12, wheel * 2.0, z + wheel), skip=("-y",))
    return PropVariant(name, length, width, body_y1 + ch, mb.finalize())

def make_unit_box():
    """1 x 1 x 1, standing on y = 0, centred on x = z = 0, one part: main."""
    mb = MeshBuilder()
    mb.box("main", (-0.5, 0.0, -0.5), (0.5, 1.0, 0.5))
    return mb.finalize()

# ---------------------------------------------------------------------------
# All variants of a city
# ---------------------------------------------------------------------------

@dataclass
class CityVariants:
    buildings: dict              # kind -> [BuildingVariant]
    cars: list                   # [PropVariant]
    unit_box: MeshData

    def triangle_count(self):
        meshes = [v.mesh for vs in self.buildings.values() for v in vs] + [c.mesh for c in self.cars] + [self.unit_box]
        return sum(m.triangle_count for m in meshes)

def generate_variants(cfg, seed):
    rng = random.Random(seed * 7919 + 17)
    buildings = {}
    for kind in BUILDING_KINDS:
        kcfg = archetype_config(cfg, kind)
        count = kcfg["variants"]
        widths = [_spread(rng, kcfg["width"], i, count) for i in range(count)]
        depths = [_spread(rng, kcfg["depth"], i, count) for i in range(count)]
        rng.shuffle(depths)
        buildings[kind] = [GENERATORS[kind](rng, kcfg, f"{kind}_{i}", widths[i], depths[i]) for i in range(count)]
    cars = [make_car(rng, f"car_{i}") for i in range(cfg.get("car_variants", 6))]
    return CityVariants(buildings, cars, make_unit_box())
