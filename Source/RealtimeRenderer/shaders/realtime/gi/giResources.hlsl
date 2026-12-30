#ifndef GI_RESOURCES_HLSL_INCL
#define GI_RESOURCES_HLSL_INCL

#include "realtime/realtimeCommon.hlsl"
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

//keep in sync with RealtimeGIData
struct GIConstants
{
	uint mode; //GI_MODE_*
	uint unchangedFrames; //since the last change, 0 in the frame of a change
	uint lightCount;
	uint referencePaths; //_DEBUG.GI.ReferencePaths
	uint environmentType; //GI_ENVIRONMENT_*
	uint environmentTexture;
	float environmentIntensity;
	float ambient; //Realtime.Lighting.Ambient
};
ConstantBuffer<GIConstants> g_gi : register(b71, space0);

static const float3 SKY_TINT = float3(0.6f, 0.7f, 1.f);

//what rays and pixels see where they hit nothing
float3 giEnvironment(float3 directionWS)
{
	if (g_gi.environmentType == GI_ENVIRONMENT_NONE)
	{
		return SKY_TINT * g_gi.ambient;
	}
	return getSkyBoxColor(directionWS, g_gi.environmentType, g_gi.environmentTexture).rgb * g_gi.environmentIntensity;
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
