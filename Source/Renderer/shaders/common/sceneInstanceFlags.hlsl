#ifndef SCENE_INSTANCE_FLAGS_HLSL_INCL
#define SCENE_INSTANCE_FLAGS_HLSL_INCL

#include "sharedIncludes/renderObjectFlags.h"
#include "sharedIncludes/cullingTypes.h"

//SceneInstanceData::getFlagsBufferView, one uint per instance
ByteAddressBuffer g_renderObjectInstanceFlags : register(t13, space0);

uint getFlagsForInstance(uint instanceIndex)
{
	return g_renderObjectInstanceFlags.Load(instanceIndex << 2);
}

//the CULL_MASK_* bits an instance's cull entries get
uint getCullMaskForInstance(uint instanceIndex)
{
	uint flags = getFlagsForInstance(instanceIndex);
	return CULL_MASK_VISIBLE | CULL_MASK_RECEIVE_SHADOW | ((flags & RENDEROBJECT_FLAG_CAST_SHADOW) != 0 ? CULL_MASK_CAST_SHADOW : 0u);
}

#endif
