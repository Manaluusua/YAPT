"""
Street grid, zoning, lots and props for the city scene (examples/load_city_scene.py).

Pure Python, no py_yapt: the result is a list of Placements that yapt/city_builder.py turns into render objects, so a
layout can be generated and checked outside the app.

  - the city square is cut into a grid of blocks by streets (every few streets a wider avenue)
  - every block gets a zone from its distance to the nearest downtown centre: towers in the core, mid-rises around it,
    houses and solid blocks further out, now and then a park
  - blocks are split into lots, each lot gets the best fitting variant of its archetype, facing the nearest street
  - props: sidewalks, street lamps, trees, parked and driving cars, statues in parks and objects standing inside
    buildings right behind a window (they can only be seen through the window)

Units are metres, +Y up, the city is centred on the origin. Everything random goes through one seeded random.Random.
"""

import math
import random
from dataclasses import dataclass, field

from yapt.city_geometry import BUILDING_KINDS, archetype_config

# meshes from the asset folder, relative to ASSET_PATH (see yapt/settings.py)
ASSET_PATHS = {
    "plane": "models/plane.glb",
    "sphere": "models/Sphere.glb",
    "bunny": "models/bunny.glb",
    "dragon": "models/dragon.glb",
    "suzanne": "models/suzanne.glb",
    "torus": "models/torus.glb",
}

# how many materials each pool gets (yapt/city_builder.py creates them), instances pick one at random
DEFAULT_POOL_SIZES = {
    "facade_house": 16, "facade_midrise": 14, "facade_tower": 12, "facade_solid": 6,
    "trim": 10, "interior": 6, "roof_flat": 4, "roof_pitched": 6,
    "sidewalk": 2, "asphalt": 1, "ground": 1, "grass": 2, "plinth": 3, "statue": 6,
    "trunk": 2, "foliage": 6, "car_paint": 14, "car_glass": 1, "car_tire": 1,
    "lamp_post": 1, "lamp_light": 1, "interior_object": 10,
}

# mesh part -> material pool ("facade" goes to the archetype's own facade pool)
PART_POOLS = {
    "trim": "trim", "interior": "interior", "roof": "roof_flat", "roof_pitched": "roof_pitched",
    "paint": "car_paint", "glass": "car_glass", "tire": "car_tire",
}

# zone weights by t = distance to the nearest downtown centre / its radius, the first row with t < t_max is used
DEFAULT_ZONES = [
    (0.55, {"tower": 0.8, "midrise": 0.2}),
    (1.0, {"tower": 0.35, "midrise": 0.55, "solid": 0.05, "park": 0.05}),
    (1.7, {"midrise": 0.55, "house": 0.2, "solid": 0.15, "park": 0.1}),
    (math.inf, {"house": 0.72, "midrise": 0.1, "solid": 0.1, "park": 0.08}),
]

DEFAULTS = {
    "size": 1000.0,
    "block_size": (60.0, 110.0),
    "street_width": (12.0, 16.0),
    "avenue_every": 4,                  # every n-th street is an avenue, 0 = none
    "avenue_width": (22.0, 28.0),
    "sidewalk_width": (3.5, 5.0),
    "curb_height": 0.15,
    "downtowns": [(0.0, 0.0, 0.25)],    # (x, z, radius) as fractions of size, or an int: that many random centres
    "downtown_radius": (0.15, 0.25),    # for random centres, fraction of size
    "zones": DEFAULT_ZONES,
    "park_chance_scale": 1.0,
    "mix_chance": 0.2,                  # chance a lot takes another archetype of the zone than its block
    "lamp_spacing": (22.0, 30.0),
    "lamp_height": (5.0, 6.5),
    "street_tree_chance": 0.6,          # per block edge, outside the tower core
    "tree_spacing": (8.0, 13.0),
    "park_tree_density": 0.006,         # per square metre
    "parking_fill": 0.45,
    "traffic_density": 0.015,           # driving cars per metre of lane
    "interior_object_chance": 0.4,      # per building with windows
    "interior_objects": (1, 3),
    "interior_assets": {"bunny": 1.0, "suzanne": 1.0, "torus": 0.7, "sphere": 0.7},
    "statue_assets": {"bunny": 1.0, "dragon": 1.0, "suzanne": 0.6, "torus": 0.4, "sphere": 0.4},
    "pool_sizes": DEFAULT_POOL_SIZES,
    "ground_margin": 1.5,               # the ground plane reaches this many city sizes out
    "camera": {"distance": 0.62, "height": 0.38, "min_height": 25.0, "target_height": 0.04},
}

def merged_config(cfg):
    out = dict(DEFAULTS)
    out.update(cfg)
    pools = dict(DEFAULT_POOL_SIZES)
    pools.update(cfg.get("pool_sizes", {}))
    out["pool_sizes"] = pools
    camera = dict(DEFAULTS["camera"])
    camera.update(cfg.get("camera", {}))
    out["camera"] = camera
    return out

# ---------------------------------------------------------------------------

@dataclass
class Placement:
    """mesh: ("building", kind, variant index) | ("car", variant index) | ("box",) | ("asset", asset name).
    position is the bottom centre, yaw in degrees about +y (yaw 90 turns the front, +z, towards +x).
    size: box -> (w, h, d); asset -> (w, h, d) exact extents, or one number for the largest extent (uniform).
    materials: part -> (pool, index), "*" for every part."""
    mesh: tuple
    position: tuple
    yaw: float = 0.0
    size: object = None
    materials: dict = field(default_factory=dict)
    tag: str = ""
    footprint: tuple = None   # (x0, x1, z0, z1), buildings only

@dataclass
class Block:
    rect: tuple               # (x0, x1, z0, z1)
    zone: str
    streets: dict             # side ("north", "south", "east", "west") -> street width

@dataclass
class CityLayout:
    placements: list
    blocks: list
    half_extent: float
    downtowns: list
    camera_position: tuple
    camera_target: tuple
    stats: dict

# ---------------------------------------------------------------------------

def _weighted(rng, weights):
    keys = [k for k, w in weights.items() if w > 0]
    return rng.choices(keys, weights=[weights[k] for k in keys], k=1)[0]

def _pick(rng, value):
    if isinstance(value, tuple):
        lo, hi = value
        if isinstance(lo, int) and isinstance(hi, int):
            return rng.randint(lo, hi)
        return rng.uniform(lo, hi)
    return value

def _rotate(x, z, yaw):
    a = math.radians(yaw)
    return x * math.cos(a) + z * math.sin(a), -x * math.sin(a) + z * math.cos(a)

def _yaw_towards(dx, dz):
    return math.degrees(math.atan2(dx, dz))


class CityLayoutBuilder:
    def __init__(self, cfg, seed, variants):
        self._cfg = merged_config(cfg)
        self._rng = random.Random(seed)
        self._variants = variants
        self._placements = []
        self._stats = {}
        self._recent = {}   # kind -> last variant index, so neighbours differ

    def _count(self, key, amount=1):
        self._stats[key] = self._stats.get(key, 0) + amount

    def _mat(self, pool):
        return (pool, self._rng.randrange(self._cfg["pool_sizes"][pool]))

    def _add(self, placement):
        self._placements.append(placement)
        return placement

    def _box(self, tag, pool, x, y, z, size, yaw=0.0, mat=None):
        return self._add(Placement(("box",), (x, y, z), yaw, size, {"*": mat or self._mat(pool)}, tag))

    def _asset(self, tag, name, pool, x, y, z, size, yaw=0.0, mat=None):
        return self._add(Placement(("asset", name), (x, y, z), yaw, size, {"*": mat or self._mat(pool)}, tag))

    # --- street grid ---------------------------------------------------------------

    def _cuts(self):
        """Alternating street / block intervals along one axis, centred on 0. Returns (blocks, streets) as
        lists of (a, b); block i lies between streets i and i + 1."""
        cfg, rng = self._cfg, self._rng
        size = cfg["size"]
        streets, blocks = [], []
        x = 0.0

        def street_width():
            index = len(streets)
            if cfg["avenue_every"] and index % cfg["avenue_every"] == cfg["avenue_every"] // 2:
                return _pick(rng, cfg["avenue_width"])
            return _pick(rng, cfg["street_width"])

        width = street_width()
        streets.append((x, x + width))
        x += width
        min_block = cfg["block_size"][0]
        while True:
            next_street = cfg["street_width"][0]
            remaining = size - x - next_street
            if remaining < min_block * 0.6:
                break
            length = min(_pick(rng, cfg["block_size"]), remaining)
            if remaining - length < min_block * 0.6 and remaining - length > 0:
                length = remaining   # don't leave a sliver
            blocks.append((x, x + length))
            x += length
            width = street_width()
            streets.append((x, x + width))
            x += width
        shift = -x * 0.5
        return ([(a + shift, b + shift) for a, b in blocks], [(a + shift, b + shift) for a, b in streets], x * 0.5)

    def _downtowns(self, half):
        cfg, rng = self._cfg, self._rng
        size = cfg["size"]
        spec = cfg["downtowns"]
        if isinstance(spec, int):
            centres = []
            for _ in range(spec):
                for _ in range(50):
                    x, z = rng.uniform(-0.3, 0.3) * size, rng.uniform(-0.3, 0.3) * size
                    if all(math.hypot(x - cx, z - cz) > 0.25 * size for cx, cz, _ in centres):
                        break
                centres.append((x, z, _pick(rng, cfg["downtown_radius"]) * size))
            return centres
        return [(x * size, z * size, r * size) for x, z, r in spec]

    def _zone_weights(self, x, z, downtowns):
        t = min(math.hypot(x - cx, z - cz) / r for cx, cz, r in downtowns)
        for t_max, weights in self._cfg["zones"]:
            if t < t_max:
                weights = dict(weights)
                if "park" in weights:
                    weights["park"] *= self._cfg["park_chance_scale"]
                return weights, t
        return {"house": 1.0}, t

    # --- lots and buildings ------------------------------------------------------------

    def _split(self, rect, lo, hi):
        x0, x1, z0, z1 = rect
        w, d = x1 - x0, z1 - z0
        if (w <= hi and d <= hi) or (w < 2 * lo and d < 2 * lo):
            return [rect]
        axis_x = (w >= d and w >= 2 * lo) or d < 2 * lo
        length = w if axis_x else d
        cut = self._rng.uniform(max(lo, length * 0.35), min(length - lo, length * 0.65))
        if axis_x:
            return self._split((x0, x0 + cut, z0, z1), lo, hi) + self._split((x0 + cut, x1, z0, z1), lo, hi)
        return self._split((x0, x1, z0, z0 + cut), lo, hi) + self._split((x0, x1, z0 + cut, z1), lo, hi)

    def _front(self, lot, inner):
        """The side of the lot closest to the street."""
        gaps = {
            "north": inner[3] - lot[3], "south": lot[2] - inner[2],
            "east": inner[1] - lot[1], "west": lot[0] - inner[0],
        }
        best = min(gaps.values())
        return self._rng.choice([side for side, gap in gaps.items() if gap - best < 0.5])

    def _fit(self, kind, frontage, depth, margin):
        variants = self._variants.buildings[kind]
        fits = [i for i, v in enumerate(variants) if v.width <= frontage - margin and v.depth <= depth - margin * 0.5]
        if not fits:
            return None
        fits.sort(key=lambda i: -variants[i].width * variants[i].depth)
        choices = fits[:3]
        if len(choices) > 1 and self._recent.get(kind) in choices:
            choices.remove(self._recent[kind])
        index = self._rng.choice(choices)
        self._recent[kind] = index
        return index

    def _place_building(self, kind, index, lot, front, base_y):
        rng = self._rng
        variant = self._variants.buildings[kind][index]
        acfg = archetype_config(self._cfg, kind)
        x0, x1, z0, z1 = lot
        w, d = variant.width, variant.depth
        setback = min(_pick(rng, acfg["setback"]), max(0.0, ((z1 - z0) if front in ("north", "south") else (x1 - x0)) - d))
        if front in ("north", "south"):
            slack = (x1 - x0) - w
            cx = (x0 + x1) * 0.5 + rng.uniform(-0.5, 0.5) * slack * 0.6
            cz = z1 - setback - d * 0.5 if front == "north" else z0 + setback + d * 0.5
            yaw = 0.0 if front == "north" else 180.0
            footprint = (cx - w * 0.5, cx + w * 0.5, cz - d * 0.5, cz + d * 0.5)
        else:
            slack = (z1 - z0) - w
            cz = (z0 + z1) * 0.5 + rng.uniform(-0.5, 0.5) * slack * 0.6
            cx = x1 - setback - d * 0.5 if front == "east" else x0 + setback + d * 0.5
            yaw = 90.0 if front == "east" else 270.0
            footprint = (cx - d * 0.5, cx + d * 0.5, cz - w * 0.5, cz + w * 0.5)

        materials = {}
        for part in variant.mesh.part_names:
            pool = f"facade_{kind}" if part == "facade" else PART_POOLS[part]
            materials[part] = self._mat(pool)
        self._add(Placement(("building", kind, index), (cx, base_y, cz), yaw, None, materials, kind, footprint))
        self._count(f"buildings_{kind}")

        # things standing just behind the windows
        if variant.spots and rng.random() < self._cfg["interior_object_chance"]:
            count = min(len(variant.spots), _pick(rng, self._cfg["interior_objects"]))
            for sx, sy, sz in rng.sample(variant.spots, count):
                rx, rz = _rotate(sx, sz, yaw)
                name = _weighted(rng, self._cfg["interior_assets"])
                self._asset("interior_object", name, "interior_object", cx + rx, base_y + sy, cz + rz,
                            rng.uniform(0.5, 1.1), rng.uniform(0.0, 360.0))
                self._count("interior_objects")
        return footprint

    def _build_lots(self, block, inner, primary, zone_weights, base_y):
        rng = self._rng
        lo, hi = archetype_config(self._cfg, primary)["lot"]
        building_weights = {k: v for k, v in zone_weights.items() if k in BUILDING_KINDS}
        for lot in self._split(inner, lo, hi):
            front = self._front(lot, inner)
            frontage = (lot[1] - lot[0]) if front in ("north", "south") else (lot[3] - lot[2])
            depth = (lot[3] - lot[2]) if front in ("north", "south") else (lot[1] - lot[0])
            kind = primary
            if building_weights and rng.random() < self._cfg["mix_chance"]:
                kind = _weighted(rng, building_weights)
            order = [kind] + [k for k in ("midrise", "house", "solid") if k != kind]
            for k in order:
                index = self._fit(k, frontage, depth, 1.0)
                if index is not None:
                    self._place_building(k, index, lot, front, base_y)
                    break
            else:
                self._yard(lot, base_y)

    def _yard(self, lot, base_y):
        """A lot nothing fits on: a couple of trees."""
        x0, x1, z0, z1 = lot
        for _ in range(max(1, int((x1 - x0) * (z1 - z0) / 60.0))):
            self._tree(self._rng.uniform(x0 + 1.5, x1 - 1.5), self._rng.uniform(z0 + 1.5, z1 - 1.5), base_y, 1.5)
        self._count("yards")

    # --- props ---------------------------------------------------------------------------

    def _tree(self, x, z, base_y, max_radius=2.5):
        rng = self._rng
        trunk = rng.uniform(1.8, 3.2)
        radius = min(rng.uniform(1.4, 2.6), max_radius)
        self._box("tree_trunk", "trunk", x, base_y, z, (0.3, trunk + radius * 0.5, 0.3))
        self._asset("tree_crown", "sphere", "foliage", x, base_y + trunk, z,
                    (radius * 2.0, radius * rng.uniform(1.8, 2.6), radius * 2.0))
        self._count("trees")

    def _lamp(self, x, z, base_y, facing):
        rng = self._rng
        height = _pick(rng, self._cfg["lamp_height"])
        self._box("lamp_post", "lamp_post", x, base_y, z, (0.16, height, 0.16))
        # arm reaching over the street
        ax, az = facing
        self._box("lamp_post", "lamp_post", x + ax * 0.6, base_y + height - 0.1, z + az * 0.6,
                  (0.1, 0.1, 1.3), yaw=_yaw_towards(ax, az))
        self._asset("lamp_light", "sphere", "lamp_light", x + ax * 1.15, base_y + height - 0.42, z + az * 1.15, (0.4, 0.4, 0.4))
        self._count("lamps")

    def _car(self, index, x, z, yaw, tag):
        car = self._variants.cars[index]
        materials = {part: self._mat(PART_POOLS[part]) for part in car.mesh.part_names}
        self._add(Placement(("car", index), (x, 0.0, z), yaw, None, materials, tag))
        self._count(tag)

    def _edges(self, rect):
        """(side, start, direction along the edge, outward normal, length) of a block rect, in xz."""
        x0, x1, z0, z1 = rect
        return [
            ("north", (x0, z1), (1.0, 0.0), (0.0, 1.0), x1 - x0),
            ("south", (x1, z0), (-1.0, 0.0), (0.0, -1.0), x1 - x0),
            ("east", (x1, z1), (0.0, -1.0), (1.0, 0.0), z1 - z0),
            ("west", (x0, z0), (0.0, 1.0), (-1.0, 0.0), z1 - z0),
        ]

    def _street_props(self, block, sidewalk, zone_t):
        cfg, rng = self._cfg, self._rng
        base_y = cfg["curb_height"]
        trees_here = zone_t > 0.55 and block.zone != "park"
        for side, (sx, sz), (dx, dz), (nx, nz), length in self._edges(block.rect):
            street = block.streets[side]
            # lamps at the curb, arm over the street
            spacing = _pick(rng, cfg["lamp_spacing"])
            s = rng.uniform(0.3, 0.7) * spacing
            while s < length - 2.0:
                self._lamp(sx + dx * s - nx * 0.5, sz + dz * s - nz * 0.5, base_y, (nx, nz))
                s += spacing
            # street trees between the lamps
            if trees_here and sidewalk >= 3.0 and rng.random() < cfg["street_tree_chance"]:
                tree_spacing = _pick(rng, cfg["tree_spacing"])
                s = rng.uniform(2.0, tree_spacing)
                while s < length - 2.0:
                    self._tree(sx + dx * s - nx * 1.4, sz + dz * s - nz * 1.4, base_y, max(1.0, (sidewalk - 1.4) * 0.8))
                    s += tree_spacing
            # parked cars along the curb, kept off the intersections
            if street >= 7.0:
                yaw = _yaw_towards(dx, dz) + (180.0 if rng.random() < 0.5 else 0.0)
                s = rng.uniform(4.0, 8.0)
                while True:
                    index = rng.randrange(len(self._variants.cars))
                    car_length = self._variants.cars[index].length
                    if s + car_length > length - 4.0:
                        break
                    if rng.random() < cfg["parking_fill"]:
                        mid = s + car_length * 0.5
                        self._car(index, sx + dx * mid + nx * 1.1, sz + dz * mid + nz * 1.1, yaw, "parked_cars")
                        s += car_length + rng.uniform(0.6, 1.8)
                    else:
                        s += rng.uniform(4.0, 9.0)
            # driving cars in the lane on this side of the street (right hand traffic), at least a car apart
            lane = 1.1 + 2.0 + 1.6
            if street * 0.5 >= lane + 1.0:
                count = int(length * cfg["traffic_density"] + rng.random())
                yaw = _yaw_towards(-dx, -dz)
                taken = []
                for _ in range(count):
                    s = rng.uniform(3.0, length - 3.0)
                    if all(abs(s - t) > 8.0 for t in taken):
                        taken.append(s)
                        index = rng.randrange(len(self._variants.cars))
                        self._car(index, sx + dx * s + nx * lane, sz + dz * s + nz * lane, yaw, "driving_cars")

    def _park(self, block, inner, base_y):
        cfg, rng = self._cfg, self._rng
        x0, x1, z0, z1 = inner
        grass_h = 0.1
        self._box("grass", "grass", (x0 + x1) * 0.5, base_y, (z0 + z1) * 0.5, (x1 - x0, grass_h, z1 - z0))
        top = base_y + grass_h
        cx, cz = (x0 + x1) * 0.5, (z0 + z1) * 0.5
        # statue on a plinth in the middle, a few smaller ones around
        statues = [(cx, cz, rng.uniform(3.0, 5.0))]
        for _ in range(rng.randint(0, 3)):
            statues.append((rng.uniform(x0 + 4, x1 - 4), rng.uniform(z0 + 4, z1 - 4), rng.uniform(1.5, 3.0)))
        placed = []
        for sx, sz, size in statues:
            plinth = size * rng.uniform(0.6, 0.9)
            if any(math.hypot(sx - px, sz - pz) < (plinth + pp) for px, pz, pp in placed):
                continue
            placed.append((sx, sz, plinth))
            ph = rng.uniform(0.8, 1.6)
            self._box("plinth", "plinth", sx, top, sz, (plinth, ph, plinth))
            self._asset("statue", _weighted(rng, cfg["statue_assets"]), "statue", sx, top + ph, sz, size, rng.uniform(0.0, 360.0))
            self._count("statues")
        # trees, kept off the statues
        area = (x1 - x0) * (z1 - z0)
        for _ in range(int(area * cfg["park_tree_density"])):
            tx, tz = rng.uniform(x0 + 2.0, x1 - 2.0), rng.uniform(z0 + 2.0, z1 - 2.0)
            if all(math.hypot(tx - px, tz - pz) > pp + 3.0 for px, pz, pp in placed):
                self._tree(tx, tz, top)
        self._count("parks")

    # --- the city --------------------------------------------------------------------

    def build(self):
        cfg, rng = self._cfg, self._rng
        x_blocks, x_streets, half_x = self._cuts()
        z_blocks, z_streets, half_z = self._cuts()
        half = max(half_x, half_z)
        downtowns = self._downtowns(half)
        curb = cfg["curb_height"]

        blocks = []
        for i, (bx0, bx1) in enumerate(x_blocks):
            for j, (bz0, bz1) in enumerate(z_blocks):
                streets = {
                    "west": x_streets[i][1] - x_streets[i][0], "east": x_streets[i + 1][1] - x_streets[i + 1][0],
                    "south": z_streets[j][1] - z_streets[j][0], "north": z_streets[j + 1][1] - z_streets[j + 1][0],
                }
                blocks.append(Block((bx0, bx1, bz0, bz1), "", streets))

        # the block nearest to each downtown centre always holds towers
        forced = set()
        for cx, cz, _ in downtowns:
            nearest = min(range(len(blocks)), key=lambda k: math.hypot((blocks[k].rect[0] + blocks[k].rect[1]) * 0.5 - cx,
                                                                         (blocks[k].rect[2] + blocks[k].rect[3]) * 0.5 - cz))
            forced.add(nearest)

        for k, block in enumerate(blocks):
            x0, x1, z0, z1 = block.rect
            cx, cz = (x0 + x1) * 0.5, (z0 + z1) * 0.5
            weights, t = self._zone_weights(cx, cz, downtowns)
            block.zone = "tower" if k in forced else _weighted(rng, weights)
            self._count(f"blocks_{block.zone}")

            sidewalk = _pick(rng, cfg["sidewalk_width"])
            self._box("sidewalk", "sidewalk", cx, 0.0, cz, (x1 - x0, curb, z1 - z0))
            inner = (x0 + sidewalk, x1 - sidewalk, z0 + sidewalk, z1 - sidewalk)
            if block.zone == "park":
                self._park(block, inner, curb)
            else:
                self._build_lots(block, inner, block.zone, weights, curb)
            self._street_props(block, sidewalk, t)

        # asphalt under the city, a ring of ground around it. The ground doesn't reach under the asphalt: two planes a
        # few cm apart z-fight from a few hundred metres away, and which one wins then depends on the draw order
        span = 2.0 * half
        self._asset("asphalt", "plane", "asphalt", 0.0, 0.0, 0.0, (span, 0.0, span))
        outer = span * (1.0 + 2.0 * cfg["ground_margin"])
        ring = 0.5 * (outer - span)
        mid = 0.5 * (span + ring)
        ground = self._mat("ground")
        for x, z, sx, sz in ((0.0, -mid, outer, ring), (0.0, mid, outer, ring), (-mid, 0.0, ring, span), (mid, 0.0, ring, span)):
            self._asset("ground", "plane", "ground", x, -0.05, z, (sx, 0.0, sz), mat=ground)

        cam = cfg["camera"]
        distance = cam["distance"] * span
        height = max(cam["min_height"], cam["height"] * span)
        azimuth = math.radians(rng.choice([45.0, 135.0, 225.0, 315.0]) + rng.uniform(-12.0, 12.0))
        camera_position = (math.sin(azimuth) * distance, height, math.cos(azimuth) * distance)
        camera_target = (0.0, cam["target_height"] * span, 0.0)

        self._stats["render_placements"] = len(self._placements)
        return CityLayout(self._placements, blocks, half, downtowns, camera_position, camera_target, self._stats)


def layout_city(cfg, seed, variants):
    return CityLayoutBuilder(cfg, seed, variants).build()
