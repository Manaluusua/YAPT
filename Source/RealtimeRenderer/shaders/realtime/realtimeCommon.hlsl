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
	float4 nearFar; //xy: near and far plane distance
	float4 cameraPositionWS;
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

//only in the CullPhase debug view (REALTIME_DEBUG_CULL_PHASE shader variant): set in the visibility target's x for
//meshlets drawn in the second culling phase
#define REALTIME_CULL_PHASE2_BIT 0x80000000u

ConstantBuffer<RealtimeViewConstants> g_realtimeView : register(b0, space0);
StructuredBuffer<MeshletGPU> g_meshlets : register(t8, space0);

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
