#ifndef GI_LIGHTS_HLSL_INCL
#define GI_LIGHTS_HLSL_INCL

#include "realtime/gi/giTracing.hlsl"
#include "realtime/realtimeLights.hlsl"

StructuredBuffer<RealtimeLightGPU> g_realtimeLights : register(t5, space0);

//The light value that arrives directly from point, spot and directional lights. One light is picked by its brightness and tested with a ray
float3 sampleGILights(float3 positionWS, float3 normalWS, float3 triangleNormalWS, inout GIRandom random)
{
	uint candidateCount = min(g_gi.lightCount, GI_LIGHT_CANDIDATES);
	bool comparesAll = candidateCount == g_gi.lightCount;

	float brightnessSum = 0.f;
	float pickedBrightness = 0.f;
	float3 pickedLight = 0.f;
	uint pickedIndex = 0;
	for (uint i = 0; i < candidateCount; ++i)
	{
		uint lightIndex = comparesAll ? i : min((uint)(random.next() * g_gi.lightCount), g_gi.lightCount - 1);
		RealtimeLightIncidence incidence = evaluateRealtimeLight(g_realtimeLights[lightIndex], positionWS);
		float cosTheta = dot(normalWS, incidence.toLightWS);
		if (cosTheta <= 0.f || dot(triangleNormalWS, incidence.toLightWS) <= 0.f)
		{
			continue;
		}
		float3 light = incidence.irradiance * cosTheta * INVPI;
		float brightness = giBrightness(light);
		brightnessSum += brightness;
		if (random.next() * brightnessSum < brightness)
		{
			pickedBrightness = brightness;
			pickedLight = light;
			pickedIndex = lightIndex;
		}
	}
	if (pickedBrightness <= 0.f)
	{
		return 0.f;
	}

	RealtimeLightGPU picked = g_realtimeLights[pickedIndex];
	if ((picked.flags & REALTIME_LIGHT_FLAG_CAST_SHADOW) != 0)
	{
		float3 toLightWS = evaluateRealtimeLight(picked, positionWS).toLightWS;
		float rayLength = picked.type == LIGHT_TYPE_DIRECTIONAL ? GI_MAX_RAY_LENGTH : distance(picked.positionRange.xyz, positionWS);
		if (!isGIRayFree(spawnRayOrigin(positionWS, triangleNormalWS, toLightWS), toLightWS, rayLength))
		{
			return 0.f;
		}
	}
	return pickedLight * (brightnessSum / pickedBrightness) * ((float)g_gi.lightCount / candidateCount);
}

#endif
