"""
Procedural city test scene for culling, huge preset. ~3 km x 3 km: ~900 blocks, six downtown clusters, ~100k render
objects. Creating the objects takes ~20 s.

SEED = None builds a new city every run (the seed is printed), a number reproduces one, env var YAPT_SCENE_SEED
overrides both. The preset lives in yapt/city_presets.py; load_city_scene.py describes the scene and picks the size with
a knob instead.

Run it via the "run script" action of the app on an empty scene; objects are added, nothing is cleared.
"""

from yapt.city_builder import build_city

SEED = None

build_city(yapt_instance, "huge", SEED)
