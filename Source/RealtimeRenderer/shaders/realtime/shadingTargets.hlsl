#ifndef SHADING_TARGETS_HLSL_INCL
#define SHADING_TARGETS_HLSL_INCL

#include "realtime/surfaceHistory.hlsl"

//the lighting pass's targets, formats in RealtimeLightingStage. Lit color = specular + albedo * diffuseWeight * diffuse
struct ShadingTargets
{
	float4 diffuse : SV_Target0; //diffuse lighting without the albedo
	float4 specular : SV_Target1; //everything that is not diffuse: specular, emission, sky
	uint4 info : SV_Target2; //packShadingInfo
};

struct ShadingInfo
{
	float3 albedo;
	float diffuseWeight; //share of the light reaching the diffuse layer
	uint subsurfaceId; //0: no subsurface scattering, otherwise instance index + 1, whose material has the diffusion profile. 24 bits
	float ambientOcclusion;
	float3 normalWS; //with the normal map
	float3 reflectance; //share of the light from the reflected directions that gets to the camera, 0 while Realtime.Reflections is off
	float roughness;
};

uint packColorAndFactor(float3 color, float factor)
{
	uint4 v = uint4(saturate(float4(sqrt(color), factor)) * 255.f + 0.5f);
	return v.x | (v.y << 8) | (v.z << 16) | (v.w << 24);
}

float4 unpackColorAndFactor(uint packed)
{
	float4 v = float4(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF, packed >> 24) / 255.f;
	return float4(v.rgb * v.rgb, v.a);
}

uint4 packShadingInfo(ShadingInfo info)
{
	uint ambientOcclusion = (uint)(saturate(info.ambientOcclusion) * 255.f + 0.5f);
	return uint4(packColorAndFactor(info.albedo, info.diffuseWeight), info.subsurfaceId | (ambientOcclusion << 24), packNormal(info.normalWS), packColorAndFactor(info.reflectance, info.roughness));
}

uint unpackSubsurfaceId(uint4 packed)
{
	return packed.y & 0xFFFFFF;
}

ShadingInfo unpackShadingInfo(uint4 packed)
{
	float4 albedoAndWeight = unpackColorAndFactor(packed.x);
	float4 reflectanceAndRoughness = unpackColorAndFactor(packed.w);
	ShadingInfo info;
	info.albedo = albedoAndWeight.rgb;
	info.diffuseWeight = albedoAndWeight.a;
	info.subsurfaceId = unpackSubsurfaceId(packed);
	info.ambientOcclusion = (packed.y >> 24) / 255.f;
	info.normalWS = unpackNormal(packed.z);
	info.reflectance = reflectanceAndRoughness.rgb;
	info.roughness = reflectanceAndRoughness.a;
	return info;
}

#endif
