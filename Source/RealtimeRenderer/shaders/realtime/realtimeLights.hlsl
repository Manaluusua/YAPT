#ifndef REALTIME_LIGHTS_HLSL_INCL
#define REALTIME_LIGHTS_HLSL_INCL

#include "sharedIncludes/lightTypes.h"
#include "common/punctualLights.hlsl"

#define REALTIME_LIGHT_FLAG_CAST_SHADOW 0x1u

//keep in sync with RealtimeLightGPU
struct RealtimeLightGPU
{
	float4 positionRange; //w: range of point and spot lights, 0 for directional lights
	float4 directionCosOuter; //emission direction
	float4 intensityCosInner; //color * intensity: radiant intensity, irradiance for directional lights
	uint type; //LIGHT_TYPE_*
	uint flags; //REALTIME_LIGHT_FLAG_*
	uint2 pad;
};

struct RealtimeLightIncidence
{
	float3 toLightWS;
	float3 irradiance; //perpendicular to toLightWS, falloffs included
};

RealtimeLightIncidence evaluateRealtimeLight(RealtimeLightGPU light, float3 positionWS)
{
	RealtimeLightIncidence result;
	if (light.type == LIGHT_TYPE_DIRECTIONAL)
	{
		result.toLightWS = -light.directionCosOuter.xyz;
		result.irradiance = light.intensityCosInner.xyz;
		return result;
	}

	float3 toLight = light.positionRange.xyz - positionWS;
	float distSqr = max(dot(toLight, toLight), 1e-8f);
	float dist = sqrt(distSqr);
	result.toLightWS = toLight / dist;

	float falloff = rangeWindow(dist, light.positionRange.w) / distSqr;
	if (light.type == LIGHT_TYPE_SPOT)
	{
		falloff *= spotFalloff(dot(-result.toLightWS, light.directionCosOuter.xyz), light.intensityCosInner.w, light.directionCosOuter.w);
	}
	result.irradiance = light.intensityCosInner.xyz * falloff;
	return result;
}

#endif
