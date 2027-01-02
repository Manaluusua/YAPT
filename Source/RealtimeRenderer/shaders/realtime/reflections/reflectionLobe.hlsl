#ifndef REFLECTION_LOBE_HLSL_INCL
#define REFLECTION_LOBE_HLSL_INCL

#include "common/ggx.hlsl"
#include "realtime/realtimeCommon.hlsl"
#include "realtime/reflections/reflectionCommon.hlsl"

//the same surfaces as in isDeltaGGX
static const float MAX_MIRROR_ROUGHNESS = 0.0448f;

//The directions that a surface reflects to the camera. Local directions have y up like in common/ggx.hlsl
struct ReflectionLobe
{
	float3 tangent;
	float3 normal;
	float3 bitangent;
	float3 toCamera; //local
	float alpha; //roughness^2, 0 for a mirror
	//Schlick's approximation, fitted to the reflectance, which is the average over the lobe
	float fresnelFacing;
	float fresnelAverage;

	bool isMirror()
	{
		return alpha == 0.f;
	}

	float3 toLocal(float3 v)
	{
		return float3(dot(v, tangent), dot(v, normal), dot(v, bitangent));
	}

	float3 toWorld(float3 v)
	{
		return tangent * v.x + normal * v.y + bitangent * v.z;
	}

	//local. Directions below the surface are possible
	float3 sampleDirection(float2 random)
	{
		return reflect(-toCamera, sampleVisibleNormalsGGX(toCamera, alpha, alpha, random.x, random.y));
	}

	//of sampleDirection, per solid angle
	float getDensity(float3 direction)
	{
		float3 halfway = normalize(toCamera + direction);
		return DGGX(halfway, alpha, alpha) / (4.f * toCamera.y * (1.f + smithLambdaGGX(toCamera, alpha, alpha)));
	}

	//Share of the light from a local direction that is reflected to the camera, divided by getDensity and the average Fresnel term
	float getWeight(float3 direction)
	{
		if (direction.y <= 0.f)
		{
			return 0.f;
		}
		float masking = 1.f + smithLambdaGGX(toCamera, alpha, alpha);
		float grazing = 1.f - saturate(dot(toCamera, normalize(toCamera + direction)));
		float fresnel = lerp(fresnelFacing, 1.f, sqr(sqr(grazing)) * grazing);
		return fresnel / fresnelAverage * masking / (masking + smithLambdaGGX(direction, alpha, alpha));
	}
};

//In pixels, how wide the cone is that a surface reflects, seen where it hits something at this distance. viewDistance: of the surface
float getLobeRadius(float alpha, float hitDistance, float viewDistance)
{
	return 2.f * alpha * hitDistance / (hitDistance + viewDistance) * g_realtimeView.nearFar.w;
}

ReflectionLobe makeReflectionLobe(ShadingInfo info, float3 toCameraWS)
{
	const float MIN_COSINE = 0.01f;
	const float MIN_FRESNEL = 0.01f;
	ReflectionLobe lobe;
	lobe.normal = info.normalWS;
	constructVectorBase(info.normalWS, lobe.tangent, lobe.bitangent);
	lobe.toCamera = lobe.toLocal(toCameraWS);
	lobe.alpha = info.roughness < MAX_MIRROR_ROUGHNESS || lobe.toCamera.y < MIN_COSINE ? 0.f : info.roughness * info.roughness;
	float reflectance = max(info.reflectance.r, max(info.reflectance.g, info.reflectance.b));
	float grazingShare = averageGrazingShare(lobe.toCamera.y, info.roughness);
	lobe.fresnelFacing = clamp((reflectance - grazingShare) / max(1.f - grazingShare, 1e-4f), MIN_FRESNEL, 1.f);
	lobe.fresnelAverage = lerp(lobe.fresnelFacing, 1.f, grazingShare);
	return lobe;
}

#endif
