"""Random changes of a scene over many frames, for motion_test.py.

All states are generated before anything is shown. show() goes from whatever is shown to any of them in one frame, so a test can play
them in order and also jump between them. Import it after yapt_harness."""

import copy
import math

import numpy as np

from py_yapt import vec3, vec4
from yapt import bending_tube
from yapt.random_shapes import q_axis_angle

#places on the floor, every object stays close to its own
COLUMNS, ROW_DEPTHS, SPACING = 7, (1.6, -0.6, -2.8), 1.75
MAX_DISTANCE = 0.4
SCALES = {"cube": 0.45, "head": 0.55, "ball": 0.45, "tube": 0.5}
SKINNED = ("ball", "tube")
MIN_SLOTS, MAX_SLOTS = 2, 5

#probabilities per frame. Per object:
START_OR_STOP, CHANGE_MESH, CHANGE_SLOT = 0.08, 0.008, 0.06
#per slot:
PLAY_OR_HOLD = 0.1
#of the scene. REPLACE deletes an object and creates another one in the same frame:
CREATE, DELETE, REPLACE = 0.06, 0.06, 0.03
CREATE_SLOT, DELETE_SLOT = 0.08, 0.08
START_OR_STOP_CAMERA, JUMP = 0.08, 0.02
LEAVE_PIPELINE = 0.02


class State:
    def __init__(self):
        self.objects = {} #key -> dict
        self.slots = {} #key -> angle and direction of bending_tube.bend
        self.camera = (0.0, 0.0, (0.0, 0.0, 0.0)) #yaw, pitch, offset
        self.is_queued = True
        self.layout_changed = False


class RandomStates:
    def __init__(self, seed, count):
        self._rng = np.random.default_rng(seed)
        self._next_key = 0
        self._playing_slots = {}
        self._camera_moves = False
        self._frames_left_out = 0
        self.changes = dict.fromkeys(["moved", "created", "deleted", "other mesh", "other slot", "slots created", "slots deleted", "left out"], 0)

        state = State()
        for _ in range(3):
            self._create_slot(state)
        for _ in range(2 * COLUMNS):
            self._create_object(state)
        self.states = [state]
        for _ in range(count):
            self.states.append(self._get_next(self.states[-1]))

    def _happens(self, probability):
        return self._rng.random() < probability

    def _choose(self, values):
        values = list(values)
        return values[self._rng.integers(len(values))]

    def _create_key(self):
        self._next_key += 1
        return self._next_key

    def _create_slot(self, state):
        key = self._create_key()
        state.slots[key] = (float(self._rng.uniform(-1.5, 1.5)), float(self._rng.uniform(0.0, 2.0 * math.pi)))
        self._playing_slots[key] = self._happens(0.7)

    def _choose_slot(self, state, mesh):
        return self._choose([None, *state.slots]) if mesh in SKINNED else None

    def _create_object(self, state):
        free = set(range(COLUMNS * len(ROW_DEPTHS))) - {obj["place"] for obj in state.objects.values()}
        if not free:
            return False
        mesh = self._choose(SCALES)
        mirrored = -1.0 if self._happens(0.3) else 1.0
        state.objects[self._create_key()] = {
            "place": self._choose(sorted(free)), "mesh": mesh, "slot": self._choose_slot(state, mesh), "moves": self._happens(0.5),
            "offset": np.zeros(3), "axis": self._rng.normal(size=3).tolist(), "angle": 0.0, "stretch": [mirrored, float(self._rng.uniform(0.7, 1.2)), 1.0]}
        state.layout_changed = True
        return True

    def _delete_object(self, state):
        if not state.objects:
            return False
        del state.objects[self._choose(state.objects)]
        state.layout_changed = True
        return True

    def _get_next(self, last):
        state = copy.deepcopy(last)
        state.layout_changed = False
        self._change_slots(state)
        self._change_objects(state)
        replaces = self._happens(REPLACE)
        if replaces or self._happens(DELETE):
            self.changes["deleted"] += self._delete_object(state)
        if replaces or self._happens(CREATE):
            self.changes["created"] += self._create_object(state)
        self._move_camera(state)

        if self._frames_left_out == 0 and self._happens(LEAVE_PIPELINE):
            self._frames_left_out = int(self._rng.integers(1, 4))
            self.changes["left out"] += 1
        state.is_queued = self._frames_left_out == 0
        self._frames_left_out = max(self._frames_left_out - 1, 0)
        return state

    def _change_slots(self, state):
        for key, (angle, direction) in state.slots.items():
            self._playing_slots[key] ^= self._happens(PLAY_OR_HOLD)
            if self._playing_slots[key]:
                turned = direction + 0.06
                state.slots[key] = (1.6 * math.sin(math.asin(np.clip(angle / 1.6, -1.0, 1.0)) + float(self._rng.uniform(-0.12, 0.2))), turned)
        if len(state.slots) > MIN_SLOTS and self._happens(DELETE_SLOT):
            deleted = self._choose(state.slots)
            del state.slots[deleted]
            self.changes["slots deleted"] += 1
            for obj in state.objects.values():
                if obj["slot"] == deleted:
                    obj["slot"] = self._choose_slot(state, obj["mesh"])
                    self.changes["other slot"] += 1
        if len(state.slots) < MAX_SLOTS and self._happens(CREATE_SLOT):
            self._create_slot(state)
            self.changes["slots created"] += 1

    def _change_objects(self, state):
        for obj in state.objects.values():
            obj["moves"] ^= self._happens(START_OR_STOP)
            if obj["moves"]:
                obj["offset"] = np.clip(obj["offset"] + self._rng.uniform(-0.12, 0.12, 3) * [1.0, 0.5, 1.0], -MAX_DISTANCE, MAX_DISTANCE)
                obj["angle"] += float(self._rng.uniform(1.0, 6.0))
                self.changes["moved"] += 1
            if self._happens(CHANGE_MESH):
                obj["mesh"] = self._choose(mesh for mesh in SCALES if mesh != obj["mesh"])
                obj["slot"] = self._choose_slot(state, obj["mesh"])
                state.layout_changed = True
                self.changes["other mesh"] += 1
            elif obj["mesh"] in SKINNED and self._happens(CHANGE_SLOT):
                slot = self._choose_slot(state, obj["mesh"])
                self.changes["other slot"] += slot != obj["slot"]
                obj["slot"] = slot

    def _move_camera(self, state):
        self._camera_moves ^= self._happens(START_OR_STOP_CAMERA)
        yaw, pitch, offset = state.camera
        if self._happens(JUMP):
            state.camera = (float(self._rng.uniform(-6, 6)), float(self._rng.uniform(-3, 3)), tuple(self._rng.uniform([-1, -0.5, -1], [1, 1, 1]).tolist()))
        elif self._camera_moves:
            steps = self._rng.uniform(-1.0, 1.0, 5) * [0.8, 0.4, 0.15, 0.08, 0.15]
            limits = np.array([8.0, 4.0, 1.2, 0.8, 1.2])
            moved = np.clip(np.array([yaw, pitch, *offset]) + steps, -limits, limits).tolist()
            state.camera = (moved[0], moved[1], tuple(moved[2:]))


class RandomScene:
    """meshes: by the names in SCALES. geometries: of the ball and the tube, which go into all slots in this order."""

    def __init__(self, scene, renderer, meshes, geometries, material):
        self._scene = scene
        self._renderer = renderer
        self._meshes = meshes
        self._geometries = geometries
        self._material = material
        self._objects = {} #key -> object and its state
        self._slots = {} #key -> slot and its pose

    def show(self, state):
        """Everything but the camera."""
        for key in [key for key in self._objects if key not in state.objects]:
            self._scene.destroy_object(self._objects.pop(key)[0])
        for key, pose in state.slots.items():
            self._show_slot(key, pose)
        for key, wanted in state.objects.items():
            self._show_object(key, wanted)
        for key in [key for key in self._slots if key not in state.slots]:
            del self._slots[key]

    def _show_slot(self, key, pose):
        slot, shown = self._slots.get(key, (None, None))
        if slot is None:
            slot = self._renderer.createPoseSlot([self._meshes[name] for name in SKINNED], bending_tube.JOINT_COUNT)
        if shown != pose:
            matrices = bending_tube.bend(*pose)
            slot.setPose(matrices, *bending_tube.get_posed_bounds(self._geometries, matrices))
        self._slots[key] = (slot, pose)

    def _show_object(self, key, wanted):
        obj, shown = self._objects.get(key, (None, None))
        if obj is None:
            obj = self._scene.create_render_object(f"motion_random_{key}")
        if shown is None or shown["mesh"] != wanted["mesh"]:
            mesh = self._meshes[wanted["mesh"]]
            #before the mesh, the last slot may not have it
            obj.setPoseSlot(None)
            obj.setMesh(mesh)
            for submesh in range(mesh.getSubmeshCount()):
                obj.setMaterial(self._material, submesh)
        slot = self._slots.get(wanted["slot"])
        obj.setPoseSlot(slot[0] if slot else None)
        row, column = divmod(wanted["place"], COLUMNS)
        position = np.array([(column - 0.5 * (COLUMNS - 1)) * SPACING, 0.0 if wanted["mesh"] == "tube" else 0.7, ROW_DEPTHS[row]]) + wanted["offset"]
        transform = obj.getTransform()
        transform.setTranslation(vec3(position.tolist()))
        transform.setOrientation(vec4(q_axis_angle(wanted["axis"] if wanted["mesh"] != "tube" else [0, 1, 0], wanted["angle"])))
        transform.setScale(vec3([SCALES[wanted["mesh"]] * stretch for stretch in wanted["stretch"]]))
        self._objects[key] = (obj, wanted)

    def clear(self):
        self.show(State())
