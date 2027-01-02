#ifndef INDIRECT_REFLECTION_HLSL_INCL
#define INDIRECT_REFLECTION_HLSL_INCL

#include "realtime/gi/giPixelLight.hlsl"
#include "realtime/reflections/reflectionCommon.hlsl"

//What a pixel reflects without a ray, the same as in the lighting pass. normalWS: interpolated
float3 getIndirectReflection(uint2 pixel, ShadingInfo info, float3 normalWS, float3 directionWS)
{
	if (g_gi.mode == GI_MODE_OFF)
	{
		return g_gi.ambient * info.ambientOcclusion;
	}
	float3 indirect = g_giLight.Load(int3(pixel, 0)).rgb * info.ambientOcclusion;
	return indirect * giDirectionRatio(unpackGIDirection(g_giDirection.Load(int3(pixel, 0))), normalWS, directionWS);
}

#endif
