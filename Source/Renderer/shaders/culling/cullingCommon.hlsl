#ifndef CULLING_COMMON_HLSL_INCL
#define CULLING_COMMON_HLSL_INCL

#include "sharedIncludes/cullingTypes.h"

//world space AABB, payload is opaque to the culling
struct CullEntryGPU
{
	float3 boundsMin;
	uint payload;
	float3 boundsMax;
	uint mask;
};

//keep in sync with CullViewGPU in CullingStage.h
struct CullViewGPU
{
	float4 planes[6]; //normalized, inside is dot(plane.xyz, p) + plane.w >= 0
	float4x4 worldToClip;
	float4x4 prevWorldToClip;
	uint includeMask;
	uint flags; //CULL_VIEW_FLAG_*
	uint2 pad;
};

uint cullGroupCount(uint itemCount)
{
	return (itemCount + CULL_THREADGROUP_SIZE - 1) / CULL_THREADGROUP_SIZE;
}

//what an indirect args writer stores for itemCount items, the shader loops over cullGroupCount groups
uint cullDispatchGroupCount(uint itemCount)
{
	return min(cullGroupCount(itemCount), CULL_MAX_DISPATCH_GROUPS);
}

//monotonic float -> uint mapping so InterlockedMin/Max order floats correctly
uint cullFloatToOrderedUint(float f)
{
	uint u = asuint(f);
	return (u & 0x80000000u) != 0 ? ~u : (u | 0x80000000u);
}

bool cullIsAabbInFrustum(CullViewGPU view, float3 center, float3 extents)
{
	[unroll]
	for (uint i = 0; i < 6; ++i)
	{
		float4 plane = view.planes[i];
		float d = dot(plane.xyz, center) + plane.w;
		float r = dot(abs(plane.xyz), extents);
		if (d + r < 0.f)
		{
			return false;
		}
	}
	return true;
}

#endif
