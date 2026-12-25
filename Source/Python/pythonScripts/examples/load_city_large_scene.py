"""
Procedural city test scene for culling, large preset. ~1 km x 1 km: ~100 blocks, several downtown clusters, ~12k
render objects.

SEED = None builds a new city every run (the seed is printed), a number reproduces one, env var YAPT_SCENE_SEED
overrides both. The preset lives in yapt/city_presets.py; load_city_scene.py describes the scene and picks the size with
a knob instead.

Run it via the "run script" action of the app on an empty scene; objects are added, nothing is cleared.
"""

from yapt.city_builder import build_city

SEED = None

build_city(yapt_instance, "large", SEED)
