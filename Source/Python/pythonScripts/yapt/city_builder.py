"""
Builds the city scene (examples/load_city_*_scene.py) in the renderer: generates the building variants
(yapt/city_geometry.py) and the layout (yapt/city_layout.py), uploads every variant once and creates one render object
per placement, plus materials, a generated sky, the sun and the camera.

Every variant is uploaded as an in-memory glTF with one primitive per part (facade, trim, interior, ...) sharing the
vertex buffers, so the regular glTF loader turns it into one Mesh with a submesh per part (and builds meshlets according
to the Resources meshlet mode). Instances then only differ in their transform and materials.
"""

import base64
import colorsys
import hashlib
import math
import os
import random
import time

import numpy as np
from pygltflib import GLTF2, Accessor, Attributes, Buffer, BufferView, Primitive, DATA_URI_HEADER
from pygltflib import Mesh as GltfMesh, FLOAT, UNSIGNED_INT, SCALAR, VEC2, VEC3, VEC4

from py_yapt import Light, Material, ResourceDimension, ResourceFormat, ResourceUsageBits, vec2, vec3, vec4
from yapt import city_geometry, city_layout
from yapt.city_presets import city_config
from yapt.random_shapes import q_axis_angle, q_mul, q_rotate, resolve_seed, to_linear, v3l
from yapt.settings import resolve_asset_path

# ---------------------------------------------------------------------------
# Material recipes, per pool: (weight, recipe). Colours are sRGB HSV ranges (converted to linear).
#   preset      Material.MaterialPreset name, PLASTIC by default
#   texture     (set name, tile size in metres) from ASSET_PATH/textures/procedural (Tools/generate_showcase_textures.py);
#               only on meshes with UVs in metres (the generated buildings), skipped when the set is missing
#   metalness, clearcoat, roughness: numbers or ranges
#   emission    lamp light: the colour is scaled by the config's lamp_emission
# ---------------------------------------------------------------------------

def _textured(name, tile, value=(0.85, 1.0), sat=(0.0, 0.12), hue=(0.0, 1.0)):
    # the ORM map scales roughness and metalness, so 1 lets the map decide
    return {"hsv": (hue, sat, value), "texture": (name, tile), "roughness": 1.0, "metalness": 1.0}

MATERIAL_RECIPES = {
    "facade_house": [
        (3, {"hsv": ((0.07, 0.13), (0.08, 0.3), (0.72, 0.9)), "roughness": (0.75, 0.95)}),    # cream plaster
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.05), (0.82, 0.95)), "roughness": (0.7, 0.9)}),       # white
        (2, {"hsv": ((0.0, 1.0), (0.15, 0.32), (0.65, 0.88)), "roughness": (0.7, 0.9)}),      # pastels
        (2, {"hsv": ((0.0, 0.04), (0.5, 0.7), (0.42, 0.6)), "roughness": (0.85, 0.95)}),      # brick
        (1, _textured("wood_planks", 2.5, value=(0.7, 1.0), sat=(0.0, 0.25), hue=(0.05, 0.1))),
    ],
    "facade_midrise": [
        (3, {"hsv": ((0.0, 0.04), (0.45, 0.7), (0.35, 0.55)), "roughness": (0.85, 0.95)}),    # brick
        (3, {"hsv": ((0.08, 0.12), (0.15, 0.35), (0.6, 0.8)), "roughness": (0.75, 0.9)}),     # sandstone
        (2, _textured("concrete", 3.0, value=(0.75, 1.0))),
        (1, {"hsv": ((0.0, 0.05), (0.35, 0.55), (0.22, 0.35)), "roughness": (0.8, 0.95)}),    # dark brick
        (1, {"hsv": ((0.0, 1.0), (0.0, 0.04), (0.82, 0.92)), "roughness": (0.6, 0.8)}),       # white render
    ],
    "facade_tower": [
        (3, _textured("concrete", 4.0, value=(0.8, 1.0))),
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.04), (0.8, 0.92)), "roughness": (0.4, 0.7)}),        # white panels
        (2, {"hsv": ((0.08, 0.12), (0.12, 0.3), (0.6, 0.78)), "roughness": (0.5, 0.8)}),      # beige stone
        (2, {"hsv": ((0.55, 0.65), (0.08, 0.25), (0.18, 0.32)), "roughness": (0.3, 0.6)}),    # dark slate
        (2, {"hsv": ((0.52, 0.6), (0.25, 0.5), (0.3, 0.5)), "roughness": (0.12, 0.3), "metalness": (0.5, 0.8)}),  # tinted metal panels
    ],
    "facade_solid": [
        (3, _textured("concrete", 3.0, value=(0.65, 0.9))),
        (2, {"hsv": ((0.07, 0.11), (0.2, 0.4), (0.5, 0.7)), "roughness": (0.8, 0.95)}),       # tan
        (1, {"preset": "METAL_ALUMINIUM", "roughness": (0.45, 0.65)}),                        # metal cladding
    ],
    "trim": [
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.03), (0.85, 0.95)), "roughness": (0.4, 0.6)}),
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.05), (0.12, 0.25)), "roughness": (0.4, 0.7)}),
        (1, {"hsv": ((0.0, 1.0), (0.0, 0.05), (0.05, 0.1)), "roughness": (0.3, 0.5), "metalness": 1.0}),
        (1, {"preset": "METAL_COPPER", "roughness": (0.35, 0.55)}),
        (2, {"preset": "METAL_ALUMINIUM", "roughness": (0.3, 0.5)}),
    ],
    "interior": [
        (3, {"hsv": ((0.08, 0.14), (0.05, 0.18), (0.78, 0.9)), "roughness": (0.8, 0.95)}),
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.04), (0.6, 0.8)), "roughness": (0.8, 0.95)}),
        (1, _textured("wood_planks", 2.0, value=(0.8, 1.0), sat=(0.0, 0.1))),
        (1, _textured("ceramic_tiles", 1.5, value=(0.85, 1.0))),
    ],
    "roof_flat": [
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.05), (0.18, 0.3)), "roughness": (0.85, 0.95)}),
        (1, {"hsv": ((0.0, 1.0), (0.0, 0.05), (0.06, 0.1)), "roughness": (0.7, 0.9)}),
        (1, _textured("concrete", 2.0, value=(0.45, 0.65))),
    ],
    "roof_pitched": [
        (3, {"hsv": ((0.01, 0.05), (0.55, 0.75), (0.4, 0.58)), "roughness": (0.6, 0.85)}),    # terracotta
        (2, {"hsv": ((0.55, 0.65), (0.1, 0.25), (0.15, 0.28)), "roughness": (0.5, 0.8)}),     # slate
        (1, {"hsv": ((0.05, 0.08), (0.4, 0.6), (0.2, 0.32)), "roughness": (0.7, 0.9)}),       # brown
    ],
    "sidewalk": [(1, {"hsv": ((0.0, 1.0), (0.0, 0.04), (0.5, 0.62)), "roughness": (0.85, 0.95)})],
    "asphalt": [(1, {"hsv": ((0.0, 1.0), (0.0, 0.03), (0.08, 0.1)), "roughness": 0.9})],
    "ground": [(1, {"hsv": ((0.2, 0.28), (0.25, 0.4), (0.25, 0.32)), "roughness": 0.95})],
    "grass": [(1, {"hsv": ((0.22, 0.3), (0.5, 0.7), (0.3, 0.45)), "roughness": 0.95})],
    "plinth": [(1, {"hsv": ((0.0, 1.0), (0.0, 0.06), (0.6, 0.8)), "roughness": (0.4, 0.7)})],
    "statue": [
        (1, {"preset": "METAL_GOLD", "roughness": (0.2, 0.4)}),
        (1, {"preset": "METAL_BRASS", "roughness": (0.25, 0.45)}),
        (1, {"preset": "METAL_COPPER", "roughness": (0.3, 0.5)}),
        (1, {"hsv": ((0.4, 0.47), (0.35, 0.5), (0.4, 0.55)), "roughness": (0.5, 0.7)}),       # patina
        (1, {"hsv": ((0.0, 1.0), (0.0, 0.03), (0.85, 0.95)), "roughness": (0.2, 0.35)}),      # marble
    ],
    "trunk": [(1, {"hsv": ((0.05, 0.08), (0.4, 0.6), (0.15, 0.25)), "roughness": 0.9})],
    "foliage": [(1, {"hsv": ((0.2, 0.33), (0.5, 0.8), (0.22, 0.42)), "roughness": (0.7, 0.9)})],
    "car_paint": [
        (4, {"hsv": ((0.0, 1.0), (0.55, 0.9), (0.3, 0.85)), "roughness": (0.15, 0.3), "clearcoat": 1.0}),
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.03), (0.85, 0.95)), "roughness": (0.15, 0.3), "clearcoat": 1.0}),
        (2, {"hsv": ((0.0, 1.0), (0.0, 0.03), (0.02, 0.05)), "roughness": (0.1, 0.25), "clearcoat": 1.0}),
        (2, {"preset": "METAL_ALUMINIUM", "roughness": (0.2, 0.35), "clearcoat": 1.0}),
    ],
    "car_glass": [(1, {"hsv": ((0.55, 0.6), (0.1, 0.2), (0.04, 0.07)), "roughness": 0.05})],
    "car_tire": [(1, {"hsv": ((0.0, 1.0), (0.0, 0.02), (0.03, 0.05)), "roughness": 0.9})],
    "lamp_post": [(1, {"hsv": ((0.0, 1.0), (0.0, 0.05), (0.08, 0.14)), "roughness": 0.5, "metalness": 1.0})],
    "lamp_light": [(1, {"hsv": ((0.0, 1.0), (0.0, 0.0), (0.0, 0.0)), "roughness": 1.0, "emission": (1.0, 0.82, 0.6)})],
    "interior_object": [
        (3, {"hsv": ((0.0, 1.0), (0.6, 0.95), (0.6, 0.95)), "roughness": (0.2, 0.5)}),        # bright plastics
        (1, {"preset": "METAL_GOLD", "roughness": (0.15, 0.35)}),
        (1, {"preset": "METAL_SILVER", "roughness": (0.1, 0.3)}),
    ],
}

TEXTURE_SET_FOLDER = "textures/procedural"

# ---------------------------------------------------------------------------

def _range(rng, value):
    return rng.uniform(*value) if isinstance(value, tuple) else value

def upload_mesh(resources, name, data):
    """MeshData -> Mesh via an in-memory glTF: one primitive per part, all sharing one vertex buffer set and one index
    buffer. Returns (meshes, primitive map) like Resources.load_meshes_from_path."""
    chunks = [data.indices, data.positions, data.normals, data.tangents, data.uvs]
    blob = b""
    views = []
    for arr in chunks:
        raw = np.ascontiguousarray(arr).tobytes()
        views.append(BufferView(buffer=0, byteOffset=len(blob), byteLength=len(raw)))
        blob += raw + b"\0" * (-len(raw) % 4)

    accessors = [Accessor(bufferView=0, byteOffset=first * 4, componentType=UNSIGNED_INT, count=count, type=SCALAR)
                 for _, first, count in data.parts]
    attr = len(accessors)
    accessors += [
        Accessor(bufferView=1, componentType=FLOAT, count=len(data.positions), type=VEC3,
                 min=data.positions.min(axis=0).tolist(), max=data.positions.max(axis=0).tolist()),
        Accessor(bufferView=2, componentType=FLOAT, count=len(data.normals), type=VEC3),
        Accessor(bufferView=3, componentType=FLOAT, count=len(data.tangents), type=VEC4),
        Accessor(bufferView=4, componentType=FLOAT, count=len(data.uvs), type=VEC2),
    ]
    attributes = Attributes(POSITION=attr, NORMAL=attr + 1, TANGENT=attr + 2, TEXCOORD_0=attr + 3)
    primitives = [Primitive(attributes=attributes, indices=i) for i in range(len(data.parts))]
    gltf = GLTF2(
        meshes=[GltfMesh(name=name, primitives=primitives)],
        accessors=accessors,
        bufferViews=views,
        buffers=[Buffer(byteLength=len(blob), uri=DATA_URI_HEADER + base64.b64encode(blob).decode("ascii"))],
    )
    cache_key = f"procedural/city/{name}/{hashlib.sha1(blob).hexdigest()[:12]}"
    return resources.load_meshes_from_gltf(gltf, cache_key)[0]


class _MeshEntry:
    """Meshes of one placeable thing: [(meshes, prim_map)] (one entry per glTF mesh), the part name of every primitive
    (None for asset files: one material for everything) and the bounds (assets only)."""

    def __init__(self, entries, parts=None, bounds=None):
        self.entries = entries
        self.parts = parts
        self.bounds = bounds


class CitySceneBuilder:
    def __init__(self, app, config, seed, log_tag="city"):
        self._app = app
        self._resources = app.get_resources()
        self._renderer = app.get_renderer()
        self._scene = app.get_scene()
        self._cfg = config
        self._seed = seed
        self._log_tag = log_tag
        self._rng = random.Random(seed * 31 + 5)
        self._meshes = {}
        self._pools = {}
        self._texture_sets = {}
        self._counter = 0
        self._object_count = 0
        self._instanced_triangles = 0

    # --- materials -------------------------------------------------------------------------

    def _texture_set(self, name):
        if name not in self._texture_sets:
            maps = {}
            for kind, fmt in (("albedo", "R8G8B8A8_SRGB"), ("normal", "R8G8B8A8_UNORM"), ("orm", "R8G8B8A8_UNORM")):
                path = f"{TEXTURE_SET_FOLDER}/{name}/{name}_{kind}.png"
                maps[kind] = self._resources.load_texture_2D(path, fmt, normal_map=kind == "normal") if os.path.exists(resolve_asset_path(path)) else None
            if maps["albedo"] is None:
                print(f"[{self._log_tag}] texture set {name} not found (Tools/generate_showcase_textures.py makes it), using plain colours")
                maps = None
            self._texture_sets[name] = maps
        return self._texture_sets[name]

    def _make_material(self, name, recipe):
        rng = self._rng
        mat = self._renderer.createMaterial(name)
        mat.setFromMaterialPreset(getattr(Material.MaterialPreset, recipe.get("preset", "PLASTIC")))
        if "hsv" in recipe:
            h, s, v = (_range(rng, c) for c in recipe["hsv"])
            mat.setAlbedo(v3l(to_linear(colorsys.hsv_to_rgb(h % 1.0, s, v))))
        if "roughness" in recipe:
            mat.setRoughness(float(_range(rng, recipe["roughness"])))
        if "metalness" in recipe:
            mat.setMetalness(float(_range(rng, recipe["metalness"])))
        if "clearcoat" in recipe:
            mat.setClearCoatAmount(float(_range(rng, recipe["clearcoat"])))
            mat.setClearCoatRoughness(0.03)
        if "emission" in recipe:
            strength = float(self._cfg.get("lamp_emission", 0.0))
            if strength > 0.0:
                mat.setEmission(v3l([c * strength for c in recipe["emission"]]))
            else:
                mat.setAlbedo(vec3(0.8))
        if "texture" in recipe:
            set_name, tile = recipe["texture"]
            maps = self._texture_set(set_name)
            if maps is not None:
                scale = vec2([1.0 / tile, 1.0 / tile])
                mat.setAlbedoTexture(maps["albedo"], scale)
                if maps["normal"] is not None:
                    mat.setNormalTexture(maps["normal"], scale)
                if maps["orm"] is not None:
                    mat.setORMTexture(maps["orm"], scale)
            else:
                mat.setMetalness(0.0)
                mat.setRoughness(0.85)
        return mat

    def _create_materials(self, pool_sizes):
        rng = self._rng
        for pool, size in pool_sizes.items():
            recipes = MATERIAL_RECIPES[pool]
            # deal the recipes by weight so every one shows up in a big enough pool
            deck = [recipe for weight, recipe in recipes for _ in range(weight)]
            rng.shuffle(deck)
            self._pools[pool] = [self._make_material(f"city_{pool}_{i}", deck[i % len(deck)]) for i in range(size)]

    def _material(self, key):
        pool, index = key
        return self._pools[pool][index]

    # --- meshes ------------------------------------------------------------------------------

    def _generated(self, key, name, data):
        if key not in self._meshes:
            self._meshes[key] = _MeshEntry([upload_mesh(self._resources, name, data)], data.part_names)
        return self._meshes[key]

    def _asset(self, name):
        key = ("asset", name)
        if key not in self._meshes:
            path = city_layout.ASSET_PATHS[name]
            gltf = GLTF2().load(resolve_asset_path(path))
            mn, mx = np.full(3, np.inf), np.full(3, -np.inf)
            for gltf_mesh in gltf.meshes:
                for primitive in gltf_mesh.primitives:
                    accessor = gltf.accessors[primitive.attributes.POSITION]
                    mn = np.minimum(mn, accessor.min)
                    mx = np.maximum(mx, accessor.max)
            self._meshes[key] = _MeshEntry(self._resources.load_meshes_from_path(path), None, (mn, mx))
        return self._meshes[key]

    # --- objects -------------------------------------------------------------------------------

    def _instantiate(self, placement, variants):
        kind = placement.mesh[0]
        scale = np.ones(3)
        offset = np.zeros(3)
        if kind == "building":
            _, building_kind, index = placement.mesh
            variant = variants.buildings[building_kind][index]
            entry = self._generated(placement.mesh, f"city_{variant.name}", variant.mesh)
            triangles = variant.mesh.triangle_count
        elif kind == "car":
            car = variants.cars[placement.mesh[1]]
            entry = self._generated(placement.mesh, f"city_{car.name}", car.mesh)
            triangles = car.mesh.triangle_count
        elif kind == "box":
            entry = self._generated(("box",), "city_unit_box", variants.unit_box)
            scale = np.asarray(placement.size, dtype=np.float64)
            triangles = variants.unit_box.triangle_count
        else:
            entry = self._asset(placement.mesh[1])
            mn, mx = entry.bounds
            extent = mx - mn
            if isinstance(placement.size, (tuple, list)):
                scale = np.array([s / e if e > 1e-6 else 1.0 for s, e in zip(placement.size, extent)])
            else:
                scale = np.full(3, placement.size / max(extent))
            centre = (mn + mx) * 0.5
            offset = np.array([-centre[0], -mn[1], -centre[2]]) * scale
            triangles = 0

        quat = q_axis_angle((0.0, 1.0, 0.0), placement.yaw)
        position = np.asarray(placement.position, dtype=np.float64) + np.array(q_rotate(quat, offset))
        orientation = vec4([quat[0], quat[1], quat[2], quat[3]])
        materials = placement.materials

        for meshes, prim_map in entry.entries:
            objects = []
            for mesh in meshes:
                self._counter += 1
                obj = self._scene.create_render_object(f"city_{placement.tag}_{self._counter}")
                obj.setMesh(mesh)
                transform = obj.getTransform()
                transform.setScale(v3l(scale))
                transform.setOrientation(orientation)
                transform.setTranslation(v3l(position))
                objects.append(obj)
            for prim_index, mapping in enumerate(prim_map):
                if mapping is None:
                    continue
                part = entry.parts[prim_index] if entry.parts else "*"
                key = materials.get(part) or materials.get("*")
                objects[mapping[0]].setMaterial(self._material(key), mapping[1])
            self._object_count += len(objects)
        self._instanced_triangles += triangles

    # --- environment, sun, camera ----------------------------------------------------------------

    def _sun_direction(self):
        sun = self._cfg["sun"]
        a, e = math.radians(sun["azimuth"]), math.radians(sun["elevation"])
        return np.array([math.sin(a) * math.cos(e), math.sin(e), math.cos(a) * math.cos(e)])

    def _setup_environment(self):
        """Long-lat sky in the layout the shader samples: u = atan2(z, x) / 2pi + 0.5, v = acos(y) / pi."""
        sky = self._cfg["sky"]
        w, h = sky.get("resolution", (1024, 512))
        theta = ((np.arange(w) + 0.5) / w - 0.5) * 2.0 * math.pi
        phi = (np.arange(h) + 0.5) / h * math.pi
        theta, phi = np.meshgrid(theta, phi)
        dirs = np.stack([np.sin(phi) * np.cos(theta), np.cos(phi), np.sin(phi) * np.sin(theta)], axis=-1)
        y = dirs[..., 1:2]

        zenith, horizon, ground = (np.array(sky[k]) for k in ("zenith", "horizon", "ground"))
        above = horizon + (zenith - horizon) * np.clip(y, 0.0, 1.0) ** 0.5
        below = horizon * 0.6 + (ground - horizon * 0.6) * np.clip(-y * 4.0, 0.0, 1.0)
        t = np.clip(y * 50.0 + 0.5, 0.0, 1.0)
        color = below + (above - below) * t

        # a soft glow around the sun, the sun itself is the directional light
        cos_angle = np.clip(dirs @ self._sun_direction(), -1.0, 1.0)
        glow = np.exp(-((1.0 - cos_angle) / max(sky.get("sun_glow_size", 0.02), 1e-4)))
        color = color + glow[..., None] * np.array(self._cfg["sun"]["color"]) * sky.get("sun_glow", 2.0)

        pixels = np.ones((h, w, 4), dtype=np.float16)
        pixels[..., :3] = color
        env_map = self._renderer.createTexture("city_sky", ResourceDimension.TEXTURE_2D, ResourceFormat.RGBA16_SFLOAT,
                                               ResourceUsageBits.COPY_DESTINATION | ResourceUsageBits.SAMPLED_TEXTURE, w, h, 1, 1)
        env_map.upload(0, 0, 1, 1, w * 8, pixels.ctypes.data, 0)
        self._renderer.getRendererVariable("World.Skycube").setTexture(env_map)
        env_var = self._renderer.getRendererVariable("World.EnvIntensityScale")
        if env_var is not None:
            env_var.setFromFloatArray([float(sky.get("intensity", 1.0))])

    def _setup_sun(self):
        sun = self._cfg["sun"]
        if sun.get("irradiance", 0.0) <= 0.0:
            return
        light = self._scene.create_light("city_sun", Light.LightType.DIRECTIONAL)
        position = self._sun_direction() * 100.0
        light.getTransform().lookAt(v3l(position), vec3([0.0, 0.0, 0.0]), vec3([0.0, 1.0, 0.0]))
        light.setColor(v3l(sun["color"]))
        light.setIntensity(float(sun["irradiance"]))

    def _setup_camera(self, layout):
        cam_cfg = self._cfg.get("camera", {})
        pos, focus = layout.camera_position, layout.camera_target
        cam = self._scene.get_main_camera()
        dx, dy, dz = focus[0] - pos[0], focus[1] - pos[1], focus[2] - pos[2]
        # camera looks down -Z: yaw about Y then pitch about X, same convention as the CameraController
        yaw = math.degrees(math.atan2(-dx, -dz))
        pitch = math.degrees(math.atan2(dy, math.hypot(dx, dz)))
        quat = q_mul(q_axis_angle((0.0, 1.0, 0.0), yaw), q_axis_angle((1.0, 0.0, 0.0), pitch))
        transform = cam.getTransform()
        transform.setTranslation(v3l(pos))
        transform.setOrientation(vec4([quat[0], quat[1], quat[2], quat[3]]))
        if "near" in cam_cfg:
            cam.setNearPlane(float(cam_cfg["near"]))
        if "far" in cam_cfg:
            cam.setFarPlane(float(cam_cfg["far"]))
        controller = self._app.get_camera_controller()
        if "move_speed" in cam_cfg and hasattr(controller, "set_movement_speed"):
            controller.set_movement_speed(cam_cfg["move_speed"])

    # --- the scene -------------------------------------------------------------------------------

    def build(self):
        start = time.time()
        variants = city_geometry.generate_variants(self._cfg, self._seed)
        layout = city_layout.layout_city(self._cfg, self._seed, variants)
        generated = time.time()

        self._create_materials(city_layout.merged_config(self._cfg)["pool_sizes"])
        self._setup_environment()
        self._setup_sun()
        for placement in layout.placements:
            self._instantiate(placement, variants)
        self._setup_camera(layout)

        tag = self._log_tag
        print(f"[{tag}] seed = {self._seed}, {2.0 * layout.half_extent:.0f} m across, {len(layout.blocks)} blocks "
              f"({generated - start:.1f}s generating, {time.time() - generated:.1f}s creating objects)")
        print(f"[{tag}]   unique meshes: {len(self._meshes)}, generated triangles: {variants.triangle_count()}, "
              f"instanced generated triangles: {self._instanced_triangles}")
        print(f"[{tag}]   render objects: {self._object_count}")
        for key in sorted(layout.stats):
            print(f"[{tag}]   {key}: {layout.stats[key]}")
        return layout


def build_city(app, size, seed=None, overrides=None):
    """Builds the city preset `size` (see yapt/city_presets.py) into app's scene and returns the layout.

    seed None makes a new city every run (the seed is printed), env var YAPT_SCENE_SEED overrides it; overrides are
    top-level config keys merged over the preset."""
    return CitySceneBuilder(app, city_config(size, overrides), resolve_seed(seed), f"city_{size}").build()
