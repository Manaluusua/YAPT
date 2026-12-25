#ifndef LIGHT_GRID_HLSL_INCL
#define LIGHT_GRID_HLSL_INCL

//the lights reaching a froxel of the view (RealtimeLightGridStage):
//	FroxelLights lights = beginFroxelLights(pixel, viewDistance, lightCount);
//	uint slot;
//	while (nextFroxelLight(lights, slot))
//	{
//		uint lightIndex = getVisibleLightIndex(slot);
//	}
//lightCount is the number of lights in the scene. The grid covers the whole depth range, not only the visible surfaces

#include "realtimeCommon.hlsl"
#include "realtime/lightGridTypes.h"
#include "sharedIncludes/cullingTypes.h"

//CullingStage visible list: uint count, padding, light index per visible light
ByteAddressBuffer g_visibleLights : register(t27, space0);
#ifdef LIGHT_GRID_BUILD
RWByteAddressBuffer g_lightGrid : register(u58, space0);
#else
ByteAddressBuffer g_lightGrid : register(t58, space0);
#endif

uint getVisibleLightCount(uint lightCount)
{
	return min(g_visibleLights.Load(0), lightCount);
}

uint getVisibleLightIndex(uint slot)
{
	return g_visibleLights.Load(CULL_LIST_HEADER_SIZE_IN_BYTES + slot * 4);
}

uint lightGridWordCount(uint lightCount)
{
	return (lightCount + LIGHT_GRID_BITS_PER_WORD - 1) / LIGHT_GRID_BITS_PER_WORD;
}

uint3 lightGridSize()
{
	uint2 resolution = (uint2)g_realtimeView.renderResolution.xy;
	return uint3((resolution + LIGHT_GRID_TILE_SIZE - 1) / LIGHT_GRID_TILE_SIZE, LIGHT_GRID_SLICES);
}

//viewDistance: along the view direction
uint lightGridSlice(float viewDistance)
{
	float2 nearFar = g_realtimeView.nearFar.xy;
	float slice = log2(max(viewDistance, nearFar.x) / nearFar.x) / log2(nearFar.y / nearFar.x) * LIGHT_GRID_SLICES;
	return min((uint)slice, LIGHT_GRID_SLICES - 1);
}

float lightGridSliceDistance(uint slice)
{
	float2 nearFar = g_realtimeView.nearFar.xy;
	return nearFar.x * pow(nearFar.y / nearFar.x, slice / (float)LIGHT_GRID_SLICES);
}

//of the froxel's first word, lightCount is the number of lights in the scene
uint lightGridAddress(uint3 froxel, uint lightCount)
{
	uint3 size = lightGridSize();
	return ((froxel.z * size.y + froxel.y) * size.x + froxel.x) * lightGridWordCount(lightCount) * 4;
}

float getViewDistance(float3 positionWS)
{
	return mul(g_realtimeView.worldToClip, float4(positionWS, 1.f)).w;
}

#ifndef LIGHT_GRID_BUILD
struct FroxelLights
{
	uint address;
	uint wordCount;
	uint word;
	uint bits; //of the current word, the slots not returned yet
};

FroxelLights beginFroxelLights(uint2 pixel, float viewDistance, uint lightCount)
{
	FroxelLights lights;
	lights.address = lightGridAddress(uint3(pixel / LIGHT_GRID_TILE_SIZE, lightGridSlice(viewDistance)), lightCount);
	lights.wordCount = lightGridWordCount(getVisibleLightCount(lightCount));
	lights.word = 0;
	lights.bits = lights.wordCount > 0 ? g_lightGrid.Load(lights.address) : 0;
	return lights;
}

//slot: of the visible list
bool nextFroxelLight(inout FroxelLights lights, out uint slot)
{
	slot = 0;
	while (lights.bits == 0)
	{
		++lights.word;
		if (lights.word >= lights.wordCount)
		{
			return false;
		}
		lights.bits = g_lightGrid.Load(lights.address + lights.word * 4);
	}
	slot = lights.word * LIGHT_GRID_BITS_PER_WORD + firstbitlow(lights.bits);
	lights.bits &= lights.bits - 1;
	return true;
}
#endif

#endif
