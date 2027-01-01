#ifndef REALTIME_SURFACE_HISTORY_HLSL_INCL
#define REALTIME_SURFACE_HISTORY_HLSL_INCL

#include "common/commonMath.hlsl"

//The textures of RealtimeSurfaceStage: distance and normal of every pixel, one for this frame and one for the previous frame. For the previous
//one see findHistory and surfaceHistoryIsValid in realtime/reprojection.hlsl

struct PixelSurface
{
	float viewDistance; //along the view direction, 0 for the sky
	float3 normalWS; //interpolated, on the camera's side of the triangle. Without a meaning for the sky
};

//octahedral, 2 x 16 bits. The axes are exact
uint packNormal(float3 normal)
{
	uint2 octahedral = (uint2)round(saturate(encodeOctahedral(normal) * 0.5f + 0.5f) * 65534.f);
	return octahedral.x | (octahedral.y << 16);
}

float3 unpackNormal(uint packed)
{
	return decodeOctahedral(float2(packed & 0xFFFF, packed >> 16) / 65534.f * 2.f - 1.f);
}

uint2 packPixelSurface(PixelSurface surface)
{
	return uint2(asuint(surface.viewDistance), packNormal(surface.normalWS));
}

PixelSurface loadPixelSurface(Texture2D<uint2> surfaces, int2 pixel)
{
	uint2 packed = surfaces.Load(int3(pixel, 0));
	PixelSurface surface;
	surface.viewDistance = asfloat(packed.x);
	surface.normalWS = unpackNormal(packed.y);
	return surface;
}

float loadViewDistance(Texture2D<uint2> surfaces, int2 pixel)
{
	return asfloat(surfaces.Load(int3(pixel, 0)).x);
}

#endif
