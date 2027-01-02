#ifndef REALTIME_COMMON_HLSL_INCL
#define REALTIME_COMMON_HLSL_INCL

#include "materials/materialsCommon.hlsl"
#include "common/sceneInstanceData.hlsl"

//keep in sync with RealtimeViewConstants
struct RealtimeViewConstants
{
	float4x4 worldToClip; //raster (reversed-Z) view projection
	float4x4 clipToWorld;
	float4 renderResolution; //xy: resolution, zw: 1/resolution
	float4 nearFar; //xy: near and far plane distance, zw: pixels per world unit along x and y at view distance 1
	float4 cameraPositionWS;
	float4x4 worldToView; //looking along -z
	float4 viewRays[3]; //world space, at view distance 1: through the corner of pixel (0, 0), change per pixel in x and in y
	//the previous frame's camera, or this one without a history. See realtime/reprojection.hlsl
	float4x4 prevWorldToClip;
	float4x4 clipToPrevClip; //exactly the identity while the camera stands still
	float4 prevCameraPositionWS;
	float4 prevViewRays[3]; //like viewRays
	float4 prevNearFar; //like nearFar
	uint4 history; //x: REALTIME_HISTORY_*, y: frame index, truncated like MeshEntryGPU::skinnedFrame
};

//Realtime.DebugView options
#define REALTIME_DEBUG_VIEW_LIT 0
#define REALTIME_DEBUG_VIEW_INSTANCES 1
#define REALTIME_DEBUG_VIEW_MESHLETS 2
#define REALTIME_DEBUG_VIEW_DEPTH 3
#define REALTIME_DEBUG_VIEW_DEPTH_PYRAMID 4
#define REALTIME_DEBUG_VIEW_CULL_PHASE 5
#define REALTIME_DEBUG_VIEW_LIGHT_COUNT 6
#define REALTIME_DEBUG_VIEW_SHADOW_TILES 7
#define REALTIME_DEBUG_VIEW_SHADOW_ATLAS 8
#define REALTIME_DEBUG_VIEW_SHADOW_FACTOR 9
#define REALTIME_DEBUG_VIEW_DIFFUSE_LIGHTING 10
#define REALTIME_DEBUG_VIEW_SPECULAR 11
#define REALTIME_DEBUG_VIEW_SUBSURFACE_RADIUS 12
#define REALTIME_DEBUG_VIEW_FROXEL_LIGHTS 13
#define REALTIME_DEBUG_VIEW_POSE_SLOTS 14
#define REALTIME_DEBUG_VIEW_MOTION 15
#define REALTIME_DEBUG_VIEW_REPROJECTION 16
#define REALTIME_DEBUG_VIEW_GI_INDIRECT 17
#define REALTIME_DEBUG_VIEW_GI_CELLS 18
#define REALTIME_DEBUG_VIEW_GI_PROBES 19
#define REALTIME_DEBUG_VIEW_GI_UPDATES 20
#define REALTIME_DEBUG_VIEW_REFLECTIONS 21
#define REALTIME_DEBUG_VIEW_REFLECTION_RAYS 22
#define REALTIME_DEBUG_VIEW_REFLECTION_HISTORY 23

//only in the CullPhase debug view (REALTIME_DEBUG_CULL_PHASE shader variant): set in the visibility target's x for
//meshlets drawn in the second culling phase
#define REALTIME_CULL_PHASE2_BIT 0x80000000u

ConstantBuffer<RealtimeViewConstants> g_realtimeView : register(b0, space0);
StructuredBuffer<MeshletGPU> g_meshlets : register(t8, space0);

//distance along the view direction from a reversed-Z depth buffer value (1 at the near plane, 0 at the far plane) of
//the GL style perspective projection
float depthToViewDistance(float depth, float2 nearFar)
{
	float n = nearFar.x;
	float f = nearFar.y;
	return n * f / (n + depth * (f - n));
}

float viewDistanceToDepth(float viewDistance, float2 nearFar)
{
	float n = nearFar.x;
	float f = nearFar.y;
	return n * (f - viewDistance) / (viewDistance * (f - n));
}

float2 getPixelsPerUnit(float viewDistance)
{
	return g_realtimeView.nearFar.zw / viewDistance;
}

//meshlets tile the submesh index range in order, find the one containing the (submesh relative) primitive
uint findMeshletForPrimitive(MeshEntryGPU meshEntry, uint primitiveIndex)
{
	uint lo = 0;
	uint hi = meshEntry.meshletCount;
	while (hi - lo > 1)
	{
		uint mid = (lo + hi) / 2;
		if (g_meshlets[meshEntry.meshletOffset + mid].firstIndex / 3 <= primitiveIndex)
		{
			lo = mid;
		}
		else
		{
			hi = mid;
		}
	}
	return meshEntry.meshletOffset + lo;
}

#endif
