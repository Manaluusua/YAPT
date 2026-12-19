#ifndef SHADING_TARGETS_HLSL_INCL
#define SHADING_TARGETS_HLSL_INCL

//the lighting pass's targets, formats in RealtimeLightingStage. Lit color = specular + albedo * diffuseWeight * diffuse
struct ShadingTargets
{
	float4 diffuse : SV_Target0; //diffuse lighting without the albedo
	float4 specular : SV_Target1; //everything that is not diffuse: specular, emission, sky
	uint2 info : SV_Target2; //packShadingInfo
};

struct ShadingInfo
{
	float3 albedo;
	float diffuseWeight; //share of the light reaching the diffuse layer
	uint subsurfaceId; //0: no subsurface scattering, otherwise instance index + 1, whose material has the diffusion profile
};

uint2 packShadingInfo(ShadingInfo info)
{
	uint4 v = uint4(saturate(float4(sqrt(info.albedo), info.diffuseWeight)) * 255.f + 0.5f);
	return uint2(v.x | (v.y << 8) | (v.z << 16) | (v.w << 24), info.subsurfaceId);
}

ShadingInfo unpackShadingInfo(uint2 packed)
{
	float4 v = float4(packed.x & 0xFF, (packed.x >> 8) & 0xFF, (packed.x >> 16) & 0xFF, packed.x >> 24) / 255.f;
	ShadingInfo info;
	info.albedo = v.rgb * v.rgb;
	info.diffuseWeight = v.a;
	info.subsurfaceId = packed.y;
	return info;
}

#endif
