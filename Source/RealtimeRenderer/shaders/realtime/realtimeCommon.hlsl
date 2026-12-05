#ifndef REALTIME_COMMON_HLSL_INCL
#define REALTIME_COMMON_HLSL_INCL

#include "materials/materialsCommon.hlsl"
#include "common/sceneInstanceData.hlsl"

//keep in sync with RealtimeViewConstants
struct RealtimeViewConstants
{
	float4x4 worldToClip;
	float4 renderResolution;
	uint4 debugView; //x: Realtime.DebugView option, y: _DEBUG.Culling.PyramidMip
	float4 nearFar; //xy: near and far plane distance
};

#define REALTIME_DEBUG_VIEW_INSTANCES 0
#define REALTIME_DEBUG_VIEW_MESHLETS 1
#define REALTIME_DEBUG_VIEW_DEPTH 2
#define REALTIME_DEBUG_VIEW_DEPTH_PYRAMID 3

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
