"""Random changes of the interior scene in every frame, for the case random of gi_test.py. Import it after yapt_harness.

The objects and pose slots come from Tests/Motion/random_scene.py, this adds what matters for light: the door, the camera in both rooms, lights
and emissive spheres that appear, move, change and disappear, and the settings of GI."""

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Motion"))

from py_yapt import Light, Material, vec3
from random_scene import RandomScene, RandomStates, State
from yapt import bending_tube

#x and z, for the camera, the lights and the emissive spheres
ROOMS = (((-5.5, -0.5), (-2.0, 2.0)), ((0.5, 5.5), (-2.0, 2.0)))
CAMERA_HEIGHTS, LIGHT_HEIGHTS = (0.6, 2.2), (0.4, 2.6)
CAMERA_STEP, LIGHT_STEP, DOOR_STEP = 0.04, 0.05, 0.05
LIGHT_RADIUS = 0.08
MAX_LIGHTS = 4 #of each kind, besides the one of the scene
SPACINGS = ("AUTO", "4", "8", "16")
AREA_SIZES = (8, 32, 64)
MODES = ("OFF", "CACHE")
MAX_OTHER_MODE_FRAMES = 4

#probabilities per frame
MOVE_DOOR, LOOK_ELSEWHERE, CHANGE_ROOM = 0.03, 0.04, 0.02
CREATE_LIGHT, DELETE_LIGHT = 0.05, 0.05
CHANGE_SPACING, CHANGE_AREA_SIZE, CHANGE_MODE = 0.01, 0.01, 0.015
#per light and frame
MOVE_LIGHT, CHANGE_LIGHT = 0.1, 0.03


class RandomInterior:
    def __init__(self, harness, interior, seed, count):
        self._harness, self._interior = harness, interior
        self._rng = np.random.default_rng(seed)
        self._scene, renderer, resources = harness._app.get_scene(), harness.renderer, harness._app.get_resources()
        geometries = [bending_tube.create_ball(12), bending_tube.create_tube(14, 10)]
        ball, tube = [bending_tube.create_mesh(renderer, f"gi_random_{i}", geometry, True) for i, geometry in enumerate(geometries)]
        self._sphere = resources.load_meshes_from_path("models/Sphere.glb")[0][0][0]
        meshes = {"cube": self._sphere, "head": resources.load_meshes_from_path("models/suzanne.glb")[0][0][0], "ball": ball, "tube": tube}
        self._materials = [renderer.createMaterial(f"gi_random_{i}") for i in range(1 + MAX_LIGHTS)]
        for material in self._materials:
            material.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
            material.setAlbedo(vec3([0.6, 0.5, 0.3]))
        self._objects = RandomScene(self._scene, renderer, meshes, geometries, self._materials[0])
        self._states = RandomStates(seed, count)
        self._frame = 0
        self._lights = [] #lights and emissive spheres with their target and, for spheres, the material
        self._names = 0
        self._door, self._door_target = 1.0, 1.0
        self._room, self._camera, self._camera_target, self._looks_at = 0, *np.array([[-4.0, 1.5, 0.0], [-2.0, 1.5, 1.0], [0.0, 1.0, 0.0]])
        self._other_mode_frames = 0
        selector = harness._app.get_pipeline_selector()
        self._pipeline, self._other_pipeline = selector.get_pipeline(), renderer.createRenderPipeline("BPT_WITH_NEE")
        self.changes = self._states.changes | dict.fromkeys(["lights created", "lights deleted", "light changes", "door moved", "jumps", "other settings", "other mode"], 0)

    def _happens(self, probability, name=None):
        happens = bool(self._rng.random() < probability)
        if name:
            self.changes[name] += happens
        return happens

    def _choose_position(self, heights, room=None):
        (x, x_end), (z, z_end) = ROOMS[self._rng.integers(2) if room is None else room]
        return self._rng.uniform([x, heights[0], z], [x_end, heights[1], z_end])

    @staticmethod
    def _approach(position, target, step):
        distance = np.linalg.norm(target - position)
        return target if distance <= step else position + (target - position) * step / distance

    def change(self):
        """The next frame."""
        self._frame += 1
        state = self._states.states[self._frame]
        self._harness._app.get_pipeline_selector()._pipeline = self._pipeline if state.is_queued else self._other_pipeline
        self._objects.show(state)
        self._change_door()
        self._change_camera()
        self._change_lights()
        self._change_settings()

    def finish(self):
        """The same as change, but the image has light, and the settings are the ones to compare with."""
        self.change()
        self._harness._app.get_pipeline_selector()._pipeline = self._pipeline
        self._door = self._door_target = max(self._door, 0.5)
        self._interior.set_door(self._door)
        self._other_mode_frames = 0
        self._harness.set_option("Realtime.GI.Mode", "PROBES")
        self._harness.set_option("Realtime.GI.Probes.Spacing", "8")

    def _change_door(self):
        if self._happens(MOVE_DOOR, "door moved"):
            self._door_target = float(self._rng.choice([0.0, 1.0, self._rng.random()]))
        if self._door != self._door_target:
            self._door += float(np.clip(self._door_target - self._door, -DOOR_STEP, DOOR_STEP))
            self._interior.set_door(self._door)

    def _change_camera(self):
        if self._happens(CHANGE_ROOM, "jumps"):
            self._room = 1 - self._room
            self._camera = self._choose_position(CAMERA_HEIGHTS, self._room)
            self._camera_target = self._camera
        if self._happens(LOOK_ELSEWHERE):
            self._camera_target = self._choose_position(CAMERA_HEIGHTS, self._room)
        self._camera = self._approach(self._camera, self._camera_target, CAMERA_STEP)
        self._looks_at = self._approach(self._looks_at, self._camera * [-0.5, 1.0, -0.5] - [0.0, 0.4, 0.0], 2.0 * CAMERA_STEP)
        self._scene.get_main_camera().getTransform().lookAt(vec3(self._camera.tolist()), vec3(self._looks_at.tolist()), vec3([0.0, 1.0, 0.0]))

    def _create_light(self):
        is_sphere = self._happens(0.5)
        used = [light["material"] for light in self._lights if (light["material"] is not None) == is_sphere]
        if len(used) == MAX_LIGHTS:
            return
        position = self._choose_position(LIGHT_HEIGHTS)
        self._names += 1
        name = f"gi_random_light_{self._names}"
        material = None
        if is_sphere:
            material = next(material for material in self._materials[1:] if material not in used)
            obj = self._scene.create_render_object(name)
            obj.setMesh(self._sphere)
            obj.setMaterial(material, 0)
            obj.getTransform().setScale(vec3(LIGHT_RADIUS))
        else:
            obj = self._scene.create_light(name, Light.LightType.SPOT if self._happens(0.5) else Light.LightType.POINT)
            obj.getTransform().lookAt(vec3(position.tolist()), vec3((position + self._rng.normal(size=3)).tolist()), vec3([0.0, 1.0, 0.0]))
            obj.setSpotConeAngles(0.4, 0.8)
        light = {"object": obj, "material": material, "position": position, "target": position}
        obj.getTransform().setTranslation(vec3(position.tolist()))
        self._set_brightness(light)
        self._lights.append(light)
        self.changes["lights created"] += 1

    def _set_brightness(self, light):
        color = self._rng.uniform(0.2, 1.0, 3)
        if light["material"] is None:
            light["object"].setColor(vec3(color.tolist()))
            light["object"].setIntensity(float(self._rng.uniform(0.2, 2.0)))
        else:
            light["material"].setEmission(vec3((color * self._rng.uniform(5.0, 60.0)).tolist()))

    def _change_lights(self):
        if self._happens(CREATE_LIGHT):
            self._create_light()
        if self._lights and self._happens(DELETE_LIGHT, "lights deleted"):
            self._scene.destroy_object(self._lights.pop(self._rng.integers(len(self._lights)))["object"])
        if self._happens(CHANGE_LIGHT, "light changes"):
            self._interior.light.setIntensity(float(self._rng.uniform(0.5, 3.0)))
        for light in self._lights:
            if self._happens(MOVE_LIGHT):
                light["target"] = self._choose_position(LIGHT_HEIGHTS, int(light["position"][0] > 0.0))
            if self._happens(CHANGE_LIGHT, "light changes"):
                self._set_brightness(light)
            if light["position"] is not light["target"]:
                light["position"] = self._approach(light["position"], light["target"], LIGHT_STEP)
                light["object"].getTransform().setTranslation(vec3(light["position"].tolist()))

    def _change_settings(self):
        if self._happens(CHANGE_SPACING, "other settings"):
            self._harness.set_option("Realtime.GI.Probes.Spacing", str(self._rng.choice(SPACINGS)))
        if self._happens(CHANGE_AREA_SIZE, "other settings"):
            self._harness.set_int("Realtime.GI.Probes.AreaSize", int(self._rng.choice(AREA_SIZES)))
        if self._other_mode_frames > 0:
            self._other_mode_frames -= 1
            if self._other_mode_frames == 0:
                self._harness.set_option("Realtime.GI.Mode", "PROBES")
        elif self._happens(CHANGE_MODE, "other mode"):
            self._other_mode_frames = int(self._rng.integers(1, MAX_OTHER_MODE_FRAMES + 1))
            self._harness.set_option("Realtime.GI.Mode", str(self._rng.choice(MODES)))

    def clear(self):
        self._objects.show(State())
        while self._lights:
            self._scene.destroy_object(self._lights.pop()["object"])
        self._harness._app.get_pipeline_selector()._pipeline = self._pipeline
        self._pipeline = self._other_pipeline = self._interior = None
