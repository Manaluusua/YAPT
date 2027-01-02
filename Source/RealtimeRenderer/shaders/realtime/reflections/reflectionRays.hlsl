#ifndef REFLECTION_RAYS_HLSL_INCL
#define REFLECTION_RAYS_HLSL_INCL

#include "common/random.hlsl"
#include "realtime/realtimeCommon.hlsl"
#include "realtime/reflections/reflectionCommon.hlsl"

//The rays of one frame: one per block of raySpacing x raySpacing pixels, for one of its pixels

static const float MAX_RAY_DISTANCE = 65504.f;

struct ReflectionRay
{
	float3 directionWS;
	float distance; //to the hit, MAX_RAY_DISTANCE if only the direction is known
	float density; //ReflectionLobe::getDensity, 0 if the direction was not chosen at random
};

uint2 packReflectionRay(ReflectionRay ray)
{
	uint density = ray.density > 0.f ? 1 + (uint)(saturate((log2(ray.density) + 32.f) / 64.f) * 65534.f + 0.5f) : 0;
	return uint2(packNormal(ray.directionWS), f32tof16(min(ray.distance, MAX_RAY_DISTANCE)) | (density << 16));
}

ReflectionRay unpackReflectionRay(uint2 packed)
{
	uint density = packed.y >> 16;
	ReflectionRay ray;
	ray.directionWS = unpackNormal(packed.x);
	ray.distance = f16tof32(packed.y & 0xFFFF);
	ray.density = density > 0 ? exp2((density - 1) / 65534.f * 64.f - 32.f) : 0.f;
	return ray;
}

//a pixel is traced once in so many frames
uint getTracedFrame(uint raySpacing)
{
	return g_realtimeView.history.y / (raySpacing * raySpacing);
}

//the pixel of a block that is traced in this frame. Blocks go through their pixels in the same order, but begin at different ones
uint2 getTracedPixel(uint2 block, uint raySpacing)
{
	if (raySpacing == 1)
	{
		return block;
	}
	uint step = (g_realtimeView.history.y + hash(block.x | (block.y << 16))) & 3;
	uint2 offset = uint2(step == 1 || step == 2 ? 1 : 0, step & 1);
	return min(block * raySpacing + offset, (uint2)g_realtimeView.renderResolution.xy - 1);
}

//evenly spread for consecutive indices (R2 sequence), [0, 1)
float2 getReflectionRandom(uint2 pixel, uint index, uint dimension)
{
	uint seed = hash(hash(pixel.x | (pixel.y << 16)) + dimension);
	return uintToFloat01(uint2(seed, hash(seed)) + index * uint2(3242174889u, 2447445414u));
}

#endif
