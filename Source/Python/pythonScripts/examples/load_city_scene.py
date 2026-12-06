"""
Procedural city, a test scene for culling: a street grid with houses, mid-rises and high-rises whose windows are real
holes (with interiors, floor slabs and sometimes a solid core), solid warehouses that block the view completely,
parks with statues, trees, street lamps and cars. Objects stand inside some of the buildings right behind a window, so
they can only be seen through it.

  - SIZE picks a preset: "small" (~100 m x 100 m, a couple of blocks), "medium" (~350 m), "large" (~1 km x 1 km,
    ~100 blocks, several downtown clusters, ~12k render objects) or "huge" (~3 km x 3 km, ~100k render objects).
    Env var YAPT_CITY_SIZE overrides it.
  - SEED = None builds a new city every run (the seed is printed), a number reproduces one, env var YAPT_SCENE_SEED
    overrides both.
  - The buildings are a set of generated variants per archetype (see "variants"), stacked with different materials and
    rotations; every variant is one mesh with a submesh per part (facade, trim, interior, roof).

Geometry: yapt/city_geometry.py, layout: yapt/city_layout.py (see DEFAULTS / DEFAULT_ARCHETYPES there for every
knob), scene setup: yapt/city_builder.py. Units are metres.

Run it via the "run script" action of the app on an empty scene; objects are added, nothing is cleared.
Asset paths are relative to ASSET_PATH ([paths] asset_path in settings.cfg / settings_local.cfg).
"""

import os

from yapt.city_builder import CitySceneBuilder
from yapt.random_shapes import resolve_seed

# ---------------------------------------------------------------------------
# Knobs
# ---------------------------------------------------------------------------

SIZE = "small"
SEED = None

COMMON = {
    "sun": {"azimuth": 35.0, "elevation": 38.0, "color": (1.0, 0.93, 0.82), "irradiance": 4.0},
    "sky": {
        "zenith": (0.22, 0.36, 0.7), "horizon": (0.72, 0.8, 0.9), "ground": (0.2, 0.19, 0.18),
        "sun_glow": 2.0, "sun_glow_size": 0.02, "intensity": 1.0, "resolution": (1024, 512),
    },
    "lamp_emission": 25.0,           # street lamp radiance, 0 turns them off
    "car_variants": 6,
}

PRESETS = {
    "small": {
        "size": 100.0,
        "block_size": (30.0, 42.0),
        "street_width": (8.0, 10.0),
        "avenue_every": 0,
        "sidewalk_width": (2.5, 3.0),
        "downtowns": [(0.0, 0.0, 0.28)],   # (x, z, radius) as fractions of size
        "mix_chance": 0.4,
        "lamp_spacing": (14.0, 20.0),
        "interior_object_chance": 0.6,
        "archetypes": {
            "house": {"variants": 8, "width": (6.5, 9.5), "depth": (6.5, 9.0), "lot": (8.0, 12.0)},
            "midrise": {"variants": 8, "width": (10.0, 16.0), "depth": (9.0, 14.0), "storeys": (4, 9), "lot": (12.0, 18.0)},
            "tower": {"variants": 5, "width": (12.0, 19.0), "depth": (12.0, 19.0), "storeys": (10, 24), "lot": (14.0, 22.0)},
            "solid": {"variants": 3, "width": (10.0, 16.0), "depth": (10.0, 15.0), "height": (5.0, 14.0), "lot": (12.0, 20.0)},
        },
        "camera": {"distance": 1.0, "height": 0.8, "near": 0.1, "far": 800.0, "move_speed": 12.0},
    },
    "medium": {
        "size": 350.0,
        "block_size": (45.0, 75.0),
        "street_width": (10.0, 14.0),
        "avenue_every": 3,
        "avenue_width": (18.0, 22.0),
        "sidewalk_width": (3.0, 4.5),
        "downtowns": [(0.05, -0.05, 0.25)],
        "lamp_spacing": (20.0, 28.0),
        "archetypes": {
            "house": {"variants": 10},
            "midrise": {"variants": 10},
            "tower": {"variants": 7, "width": (16.0, 30.0), "depth": (16.0, 28.0), "storeys": (14, 42), "lot": (20.0, 36.0)},
            "solid": {"variants": 4},
        },
        "camera": {"near": 0.1, "far": 2000.0, "move_speed": 40.0},
    },
    "large": {
        "size": 1000.0,
        "block_size": (60.0, 110.0),
        "street_width": (12.0, 16.0),
        "avenue_every": 4,
        "avenue_width": (22.0, 28.0),
        "sidewalk_width": (3.5, 5.0),
        "downtowns": 3,                    # random centres...
        "downtown_radius": (0.14, 0.22),   # ...with these radii (fractions of size)
        "lamp_spacing": (28.0, 38.0),
        "parking_fill": 0.35,
        "interior_object_chance": 0.3,
        "car_variants": 8,
        "archetypes": {
            "house": {"variants": 16},
            "midrise": {"variants": 14},
            "tower": {"variants": 12},
            "solid": {"variants": 6},
        },
        "camera": {"near": 0.25, "far": 4500.0, "move_speed": 120.0},
    },
    "huge": {
        # ~3 km x 3 km, ~900 blocks, ~100k render objects
        "size": 3000.0,
        "block_size": (60.0, 110.0),
        "street_width": (12.0, 16.0),
        "avenue_every": 4,
        "avenue_width": (22.0, 28.0),
        "sidewalk_width": (3.5, 5.0),
        "downtowns": 6,
        "downtown_radius": (0.06, 0.1),
        "lamp_spacing": (28.0, 38.0),
        "parking_fill": 0.35,
        "interior_object_chance": 0.3,
        "car_variants": 10,
        "ground_margin": 0.5,
        "archetypes": {
            "house": {"variants": 20},
            "midrise": {"variants": 18},
            "tower": {"variants": 16},
            "solid": {"variants": 8},
        },
        "camera": {"distance": 0.45, "height": 0.2, "near": 0.5, "far": 9000.0, "move_speed": 300.0},
    },
}

# ---------------------------------------------------------------------------

size = os.environ.get("YAPT_CITY_SIZE", SIZE).strip().lower()
if size not in PRESETS:
    print(f"[city] unknown size {size}, using {SIZE} (one of {', '.join(PRESETS)})")
    size = SIZE
config = dict(COMMON)
config.update(PRESETS[size])

CitySceneBuilder(yapt_instance, config, resolve_seed(SEED), f"city_{size}").build()
