#ifndef GI_RESOURCES_HLSL_INCL
#define GI_RESOURCES_HLSL_INCL

#include "realtime/realtimeCommon.hlsl"
#include "realtime/surfaceHistory.hlsl"
#include "realtime/gi/giTypes.h"

//All registers of global illumination. Every number belongs to one resource, because all types share one range on Vulkan
//b71: GIConstants
//t72: giLight
//t73: giDirection
//u74: giLight, where it is written
//u75: giDirection, where it is written
//u76, u77: averages of giReference.comp
//t78: the scene's acceleration structure (giTracing.hlsl)
//u79: target of giDebugView.comp
//t80: the same in visibilityDebugResolve.frag
//t81: LightTreeNode (lightTree.hlsl)
//t82: light indices of the trees (lightTree.hlsl)
//t83: averaged environment
//u84: target of giEnvironment.comp
//t85: its first result, where the second pass reads it
//u86 to u90: keys, request frames, cells, state and requests of the world cache (worldCache.hlsl). Read only shaders use t
//u91: arguments for the passes over the requests (cacheRequests.comp)
//u92: granted requests
//u93: arguments for the pass over the granted requests (cacheRequests.comp)
//u94 to u98: probes, their light, records of the rays, light for pixels and the lists of probes (screenProbes.hlsl). Read only shaders use t
//t99: distance and normal of every pixel, from RealtimeSurfaceStage
//u100, u101: probes that are updated in this frame, and arguments for the passes over them (probeRequests.comp). Read only shaders use t
//t102 to t104: probes of the previous frame, their light and their light for pixels (probeReproject.comp)
//t105: displacement of every pixel, from RealtimeMotionStage
//t106: giLight of the previous frame
//t107: distance and normal of the previous frame's pixels
//u108: requests of the tiles for updates of their probes (probeRequests.comp). Read only shaders use t

//keep in sync with RealtimeGIData
struct GIConstants
{
	uint mode; //GI_MODE_*
	uint unchangedFrames; //since the last change, 0 in the frame of a change
	uint referencePaths; //_DEBUG.GI.ReferencePaths
	uint referenceUsesAveragedEnvironment; //_DEBUG.GI.ReferenceEnvironment
	uint punctualLightCount; //point and spot lights
	uint directionalLightCount;
	uint emitterCount;
	uint environmentType; //GI_ENVIRONMENT_*
	uint environmentTexture;
	float environmentIntensity;
	float ambient; //Realtime.Lighting.Ambient
	uint frame; //only counts the frames in which global illumination runs
	uint randomSeed; //of the frame, for everything that averages less than all unchanged frames
	float cacheCellScale; //Realtime.GI.Cache.CellScale
	uint cacheUpdateBudget; //0xFFFFFFFF: no limit
	uint probeSpacing; //pixels per side of a tile
	uint probeAreaTiles; //tiles per side of an area, 1, 2, 4 or 8
};
ConstantBuffer<GIConstants> g_gi : register(b71, space0);
Texture2D<float4> g_giAveragedEnvironment : register(t83, space0);

static const float3 SKY_TINT = float3(0.6f, 0.7f, 1.f);

//what pixels see where they hit nothing, and the paths of REFERENCE
float3 giEnvironment(float3 directionWS)
{
	if (g_gi.environmentType == GI_ENVIRONMENT_NONE)
	{
		return SKY_TINT * g_gi.ambient;
	}
	return getSkyBoxColor(directionWS, g_gi.environmentType, g_gi.environmentTexture).rgb * g_gi.environmentIntensity;
}

//giEnvironment averaged over fields of about 14 degrees. The same on average, but no field is much brighter than the others
float3 giAveragedEnvironment(float3 directionWS)
{
	if (g_gi.environmentType == GI_ENVIRONMENT_NONE)
	{
		return SKY_TINT * g_gi.ambient;
	}
	uint2 field = min((uint2)((encodeOctahedral(directionWS) * 0.5f + 0.5f) * GI_ENVIRONMENT_SIZE), GI_ENVIRONMENT_SIZE - 1);
	return g_giAveragedEnvironment.Load(int3(field, 0)).rgb * g_gi.environmentIntensity;
}

float giBrightness(float3 light)
{
	return dot(light, float3(0.2126f, 0.7152f, 0.0722f));
}

//giDirection: the average direction the light comes from. Its length goes from 0 (from everywhere) to 1 (from one point)
uint packGIDirection(float3 direction)
{
	float directionLength = min(length(direction), 1.f);
	if (directionLength < 1e-3f)
	{
		return 0;
	}
	uint2 octahedral = (uint2)round(saturate(encodeOctahedral(direction / length(direction)) * 0.5f + 0.5f) * 2047.f);
	return octahedral.x | (octahedral.y << 11) | ((uint)round(directionLength * 1023.f) << 22);
}

float3 unpackGIDirection(uint packed)
{
	float2 octahedral = float2(packed & 0x7FF, (packed >> 11) & 0x7FF) / 2047.f * 2.f - 1.f;
	return decodeOctahedral(octahedral) * ((packed >> 22) / 1023.f);
}

#endif
