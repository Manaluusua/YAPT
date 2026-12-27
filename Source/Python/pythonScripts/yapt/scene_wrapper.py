from py_yapt import BoneMask, CharacterObject, Scene, vec3
from yapt.camera_controller import CameraController

#options of Animation.Playback
PLAYBACK_PLAYING = 0
PLAYBACK_STOPPED = 1

class SceneWrapper:
    def __init__(self, renderer):
        self._renderer = renderer
        self._scene = Scene()
        self._scene.init(self._renderer)
        self._cam = CameraController(self._scene.getMainCamera())
        self._objects = set()
        self._playback = renderer.getRendererVariable("Animation.Playback")

    def shutdown(self):
        self._objects.clear()
        self._playback = None
        self._scene.shutdown()

        
    def get_scene(self):
        return self._scene

    def get_camera_controller(self):
        return self._cam


    def update(self, dt):
        self._cam.update(dt);
        self._scene.update(dt);


    def create_render_object(self, name):
        ro = self.get_scene().createRenderObject(name)
        self._objects.add(ro)
        return ro

    def create_scene_object(self, name):
       ro = self.get_scene().createSceneObject(name)
       self._objects.add(ro)
       return ro

    def create_light(self, name, light_type):
        light = self.get_scene().createLight(name, light_type)
        self._objects.add(light)
        return light

    #asset: see Resources.load_character. Shows the rest pose until play() is called
    def create_character(self, name, asset):
        character = self.get_scene().createCharacterObject(name, asset.definition)
        for part, materials in zip(character.getParts(), asset.part_materials):
            for submesh_index, material in enumerate(materials):
                part.setMaterial(material, submesh_index)
        character.getTransform().setTranslation(vec3(asset.position))
        self._objects.add(character)
        return character

    def set_animation_playing(self, playing):
        self._playback.setSelectedOption(PLAYBACK_PLAYING if playing else PLAYBACK_STOPPED)

    def is_animation_playing(self):
        return self._playback.getSelectedOption() == PLAYBACK_PLAYING

    #for CharacterObject.addLayer. The weights (1 by default) also count for the bones below, bones that are not below a named one get 0
    def create_bone_mask(self, asset, bone_names, weights=None):
        return BoneMask(asset.definition, bone_names, weights)

    #the clock that all characters follow, in seconds. Both also work while the animation is stopped
    def set_animation_time(self, seconds):
        self.get_scene().setAnimationTime(seconds)

    def step_animation(self, seconds):
        self.get_scene().stepAnimation(seconds)

    def get_animation_time(self):
        return self.get_scene().getAnimationTime()

    def destroy_object(self, obj):
        if obj not in self._objects:
            print(f"{obj.getName()} belongs to a character, only the whole character can be destroyed")
            return
        self._objects.remove(obj)

    def get_all_objects_list(self):
        parts = [part for obj in self._objects if isinstance(obj, CharacterObject) for part in obj.getParts()]
        return list(self._objects) + parts

    def get_main_camera(self):
        return self.get_scene().getMainCamera()