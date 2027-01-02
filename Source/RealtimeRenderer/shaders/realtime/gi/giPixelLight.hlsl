#ifndef GI_PIXEL_LIGHT_HLSL_INCL
#define GI_PIXEL_LIGHT_HLSL_INCL

#include "realtime/gi/giResources.hlsl"

//The indirect light of every pixel, for passes behind global illumination. giLight is the light around the interpolated normal, giDirectionRatio adapts it
//to other directions

//a single pixel while GI is off
Texture2D<float4> g_giLight : register(t72, space0);
Texture2D<uint> g_giDirection : register(t73, space0);

//light around direction when the average direction of all light is lightDirection, 1 for light from everywhere.
//Like 1 + 2 * dot(lightDirection, direction), but never negative (non-linear L1 reconstruction, Geomerics)
float giLightAround(float3 lightDirection, float3 direction)
{
	float directionLength = length(lightDirection);
	float towardsLight = saturate(0.5f + 0.5f * dot(lightDirection, direction) / max(directionLength, 1e-4f));
	float exponent = 1.f + 2.f * directionLength;
	return lerp((exponent + 1.f) * pow(towardsLight, exponent), 1.f, (1.f - directionLength) / (1.f + directionLength));
}

//light around direction compared with the light around normalWS
float giDirectionRatio(float3 lightDirection, float3 normalWS, float3 direction)
{
	return giLightAround(lightDirection, direction) / max(0.05f, giLightAround(lightDirection, normalWS));
}

#endif
