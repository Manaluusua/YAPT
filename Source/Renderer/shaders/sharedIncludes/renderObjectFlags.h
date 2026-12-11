#ifndef RENDER_OBJECT_FLAGS_H
#define RENDER_OBJECT_FLAGS_H

//shared by C++ and HLSL: RenderObject::setFlags bits, uploaded per instance by SceneInstanceData
#define RENDEROBJECT_FLAG_CAST_SHADOW 0x1u
//the object changes every frame (e.g. animates), shadows it casts are re-rendered every frame instead of cached
#define RENDEROBJECT_FLAG_SHADOW_ALWAYS_INVALIDATE 0x2u
#define RENDEROBJECT_FLAGS_DEFAULT RENDEROBJECT_FLAG_CAST_SHADOW

#endif
