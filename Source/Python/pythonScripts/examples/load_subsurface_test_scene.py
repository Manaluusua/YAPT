from py_yapt import Material, Light, vec4, vec3, vec2
from yapt.utility import *
from PySide6.QtGui import QQuaternion, QVector3D
import math

#Stanford dragons with the same albedo, from left to right: plain diffuse, full subsurface with a tiny radius (should look like the plain diffuse one),
#half subsurface, full subsurface and full subsurface with a large radius (soft, translucent, red scattering furthest).
#The thin horns, claws and spines show the translucency most clearly.
#The unidirectional and bidirectional integrators should agree. Realtime scatters on screen only, light passing through thin parts is missing there.

resources = yapt_instance.get_resources()
renderer = yapt_instance.get_renderer()
scene = yapt_instance.get_scene()

def createObject(name, meshPath, pos, scale):
    mesh_array, prim_mapping = resources.load_meshes_from_path(meshPath)[0]
    obj = scene.create_render_object(f"{name}_obj")
    mat = renderer.createMaterial(f"{name}_mat")
    mat.setFromMaterialPreset(Material.MaterialPreset.PLASTIC)
    mat.setRoughness(0.2)

    obj.setMesh(mesh_array[0])
    obj.setMaterial(mat, 0)

    obj.getTransform().setScale(vec3(scale))
    obj.getTransform().setTranslation(pos)

    return obj, mesh_array[0], mat

def createGround():
    obj, mesh, mat = createObject("groundPlane", "models/plane.glb", v3(0, -30, 0), 2000)
    mat.setRoughness(0.5)
    mat.setAlbedo(v3(0.5, 0.5, 0.5))

def createLight(name, lightType, position, target, color, intensity):
    light = scene.create_light(name, lightType)
    light.getTransform().lookAt(v3(*position), v3(*target), v3(0, 1, 0))
    light.setColor(v3(*color))
    light.setIntensity(intensity)
    return light

def createLights():
    key = createLight("keyLight", Light.LightType.SPOT, (0, 150, 100), (0, -10, 0), (1.0, 0.95, 0.9), 100000.0)
    key.setSpotConeAngles(0.7, 0.9)
    createLight("rimLight", Light.LightType.DIRECTIONAL, (-120, 100, -100), (0, 0, 0), (0.8, 0.9, 1.0), 1.5)

def createDragons():
    #(subsurface amount, radius scale)
    settings = [(0.0, 5.0), (1.0, 0.01), (0.5, 5.0), (1.0, 5.0), (1.0, 10.0)]
    spacing = 70
    for i, (amount, radius_scale) in enumerate(settings):
        x = (i - (len(settings) - 1) * 0.5) * spacing
        #dragon.glb is ~0.2 units long with its base at y = 0, scale it up and stand it on the ground
        obj, mesh, mat = createObject(f"sssDragon{i}", "models/xyzrgb_dragon.glb", v3(x, -30, 0), 300)
        mat.setAlbedo(v3(0.8, 0.35, 0.25))
        mat.setRoughness(0.3)
        mat.setSubsurfaceAmount(amount)
        mat.setSubsurfaceRadius(v3(1.0, 0.2, 0.1))
        mat.setSubsurfaceRadiusScale(radius_scale)

env_map = resources.load_texture_2D("textures/envmaps/photo_studio_loft_hall_4k.exr", "R16G16B16A16_SFLOAT")
if(env_map != None):
    renderer.getRendererVariable("World.Skycube").setTexture(env_map)

renderer.getRendererVariable("World.EnvIntensityScale").setFromFloatArray([0.05])

createGround()
createLights()
createDragons()

cam_transform = scene.get_main_camera().getTransform()
cam_transform.setTranslation(vec3([0, 40, 330]))
cam_rot_q = QQuaternion.fromAxisAndAngle(QVector3D(1, 0, 0), -10)
cam_transform.setOrientation(vec4([cam_rot_q.x(), cam_rot_q.y(), cam_rot_q.z(), cam_rot_q.scalar()]))
