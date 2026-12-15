"""
Procedural city, a test scene for culling: a street grid with houses, mid-rises and high-rises whose windows are real
holes (with interiors, floor slabs and sometimes a solid core), solid warehouses that block the view completely,
parks with statues, trees, street lamps and cars. Objects stand inside some of the buildings right behind a window, so
they can only be seen through it.

Each size also has its own script: load_city_small_scene.py, load_city_medium_scene.py, load_city_large_scene.py and
load_city_huge_scene.py. This one picks the size with a knob:

  - SIZE picks a preset: "small" (~100 m x 100 m, a couple of blocks), "medium" (~350 m), "large" (~1 km x 1 km,
    ~100 blocks, several downtown clusters, ~12k render objects) or "huge" (~3 km x 3 km, ~100k render objects).
    Env var YAPT_CITY_SIZE overrides it.
  - SEED = None builds a new city every run (the seed is printed), a number reproduces one, env var YAPT_SCENE_SEED
    overrides both.
  - The buildings are a set of generated variants per archetype (see "variants"), stacked with different materials and
    rotations; every variant is one mesh with a submesh per part (facade, trim, interior, roof).

Presets: yapt/city_presets.py, geometry: yapt/city_geometry.py, layout: yapt/city_layout.py (see DEFAULTS /
DEFAULT_ARCHETYPES there for every knob), scene setup: yapt/city_builder.py. Units are metres.

Run it via the "run script" action of the app on an empty scene; objects are added, nothing is cleared.
Asset paths are relative to ASSET_PATH ([paths] asset_path in settings.cfg / settings_local.cfg).
"""

from yapt.city_builder import build_city
from yapt.city_presets import resolve_size

SIZE = "small"
SEED = None

build_city(yapt_instance, resolve_size(SIZE), SEED)
