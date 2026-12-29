from py_yapt import BoneMask, CharacterObject, Scene, vec3
from yapt.animation_loader import CharacterAsset
from yapt.camera_controller import CameraController

#options of Animation.Playback
PLAYBACK_PLAYING = 0
PLAYBACK_STOPPED = 1

#of a CharacterAsset or an AnimationClip
def _get_skeleton(source):
    return (source.definition if isinstance(source, CharacterAsset) else source).getSkeleton()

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

    #For character.setSkinningGroup. When more than max_unique_poses members play the same clip in the same way, they share that many poses. 0: they never share.
    #update_rate: poses per second, held in between. 0: every frame. It falls to min_update_rate (0: it doesn't) for members that are lower on screen than full_rate_screen_size,
    #which is relative to the height of the screen.
    #speed_tolerance: relative difference between speeds that still counts as the same
    def create_skinning_group(self, max_unique_poses=32, update_rate=0.0, min_update_rate=0.0, full_rate_screen_size=0.25, speed_tolerance=0.1):
        return self.get_scene().createSkinningGroup(max_unique_poses, update_rate, min_update_rate, full_rate_screen_size, speed_tolerance)

    def set_animation_playing(self, playing):
        self._playback.setSelectedOption(PLAYBACK_PLAYING if playing else PLAYBACK_STOPPED)

    def is_animation_playing(self):
        return self._playback.getSelectedOption() == PLAYBACK_PLAYING

    #for CharacterObject.addLayer. The weights (1 by default) also count for the bones below, bones that are not below a named one get 0
    def create_bone_mask(self, asset, bone_names, weights=None):
        return BoneMask(asset.definition, bone_names, weights)

    #For clips of a skeleton with other bones or another rest pose. source: one of the clips or the CharacterAsset that they are made for,
    #target: the CharacterAsset that plays them. Clips that are already playing change too.
    #bones: {bone of the target: bone of the source, or None for no match}, where the names don't say enough
    #moving_bones: bones of the target that also move relative to their parent, such as props
    #turn: of the source around y in degrees, None: found from where the legs are
    def set_retarget_settings(self, source, target, bones=None, moving_bones=(), turn=None):
        self.get_scene().setRetargetSettings(_get_skeleton(source), _get_skeleton(target), bones or {}, list(moving_bones), turn)

    #which bones belong together, also printed when a character plays such a clip for the first time
    def get_retarget_report(self, source, target):
        return self.get_scene().getRetargetReport(_get_skeleton(source), _get_skeleton(target))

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