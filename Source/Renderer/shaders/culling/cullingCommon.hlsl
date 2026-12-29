#ifndef CULLING_COMMON_HLSL_INCL
#define CULLING_COMMON_HLSL_INCL

#include "sharedIncludes/cullingTypes.h"
#include "sharedIncludes/depthConventions.h"
#include "globalDefinitions.hlsl"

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

float cullOrderedUintToFloat(uint u)
{
	return asfloat((u & 0x80000000u) != 0 ? (u & 0x7FFFFFFFu) : ~u);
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

//true if the AABB lies behind the farthest depth a depth pyramid (DepthPyramidBuilder: reversed-Z, min per texel) stores
//under its screen rect. worldToClip is the raster view projection (RenderView::getViewProjectionRaster) the pyramid's
//depth was rendered with.
bool cullIsAabbOccluded(float4x4 worldToClip, float3 boundsMin, float3 boundsMax, Texture2D<float> pyramid)
{
	float2 uvMin = float2(1.f, 1.f);
	float2 uvMax = float2(0.f, 0.f);
	float nearestDepth = DEPTH_FAR;
	[unroll]
	for (uint i = 0; i < 8; ++i)
	{
		float3 corner = float3((i & 1) != 0 ? boundsMax.x : boundsMin.x, (i & 2) != 0 ? boundsMax.y : boundsMin.y, (i & 4) != 0 ? boundsMax.z : boundsMin.z);
		float4 clip = mul(worldToClip, float4(corner, 1.f));
		//reaches the near plane, nothing in front of it can be trusted
		if (clip.w <= 1e-5f)
		{
			return false;
		}
		float3 ndc = clip.xyz / clip.w;
		float2 uv = platformNdcToUV(ndc.xy);
		uvMin = min(uvMin, uv);
		uvMax = max(uvMax, uv);
		nearestDepth = depthNearer(nearestDepth, ndc.z);
	}
	uvMin = saturate(uvMin);
	uvMax = saturate(uvMax);

	uint width, height, mipCount;
	pyramid.GetDimensions(0, width, height, mipCount);
	//the mip where the rect spans at most two texels per axis
	float2 extent = (uvMax - uvMin) * float2(width, height);
	uint mip = min((uint)ceil(log2(max(max(extent.x, extent.y), 1.f))), mipCount - 1);
	uint2 mipSize = max(uint2(width, height) >> mip, uint2(1, 1));
	uint2 p0 = min(uint2(uvMin * float2(mipSize)), mipSize - 1);
	uint2 p1 = min(uint2(uvMax * float2(mipSize)), mipSize - 1);

	float farthest = depthFarther(depthFarther(pyramid.Load(int3(p0, mip)), pyramid.Load(int3(p1.x, p0.y, mip))),
		depthFarther(pyramid.Load(int3(p0.x, p1.y, mip)), pyramid.Load(int3(p1, mip))));
	return depthIsFarther(nearestDepth, farthest);
}

#endif
