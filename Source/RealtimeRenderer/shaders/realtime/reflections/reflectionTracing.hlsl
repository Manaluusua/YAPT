#ifndef REFLECTION_TRACING_HLSL_INCL
#define REFLECTION_TRACING_HLSL_INCL

#include "realtime/reflections/indirectReflection.hlsl"
#include "realtime/reflections/reflectionLobe.hlsl"
#include "realtime/reflections/reflectionRays.hlsl"
#include "realtime/reprojection.hlsl"

//What reflectScreen.comp and reflectRays.comp share: the ray of a pixel, the light that it finds on visible surfaces and in the sky, and its result

Texture2D<uint4> g_shadingInfo : register(t5, space0);
Texture2D<float4> g_fineEnvironment : register(t85, space0);
Texture2D<uint2> g_pixelSurfaces : register(t99, space0);
Texture2D<float4> g_litColor : register(t110, space0);
RWByteAddressBuffer g_stats : register(u114, space0);
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> g_rayLight : register(u115, space0);
[[vk::image_format("rg32ui")]]
RWTexture2D<uint2> g_rays : register(u117, space0);
[[vk::image_format("rgba16f")]]
RWTexture2D<float4> g_hitDisplacement : register(u119, space0);

static const float MIN_RAY_ELEVATION = 0.01f;
static const uint MAX_DIRECTION_ATTEMPTS = 4;

struct TracedReflection
{
	ReflectionRay ray;
	float4 light; //a: REFLECTION_SOURCE_*
	float4 hitDisplacement; //see loadDisplacement
};

void writeReflection(uint2 block, TracedReflection reflection)
{
	g_rayLight[block] = reflection.light;
	g_rays[block] = packReflectionRay(reflection.ray);
	if (haveSurfacesMoved())
	{
		g_hitDisplacement[block] = reflection.hitDisplacement;
	}
}

void countReflection(uint counter, uint value)
{
	g_stats.InterlockedAdd(counter * 4, value);
}

//normal maps and coarse triangles can mirror rays into their own surface
float3 keepAboveSurface(float3 directionWS, float3 normalWS)
{
	return normalize(directionWS + normalWS * max(MIN_RAY_ELEVATION - dot(directionWS, normalWS), 0.f));
}

//a pixel that sends a ray
struct Reflector
{
	uint2 pixel;
	ShadingInfo info;
	PixelSurface surface;
	float3 start; //from the camera
	float3 mirroredWS;

	float3 getIndirectLight()
	{
		return getIndirectReflection(pixel, info, surface.normalWS, mirroredWS);
	}

	//the same one for both ways to trace it, without a hit
	ReflectionRay chooseRay(uint raySpacing)
	{
		ReflectionLobe lobe = makeReflectionLobe(info, -normalize(start));
		ReflectionRay ray;
		ray.distance = MAX_RAY_DISTANCE;
		for (uint attempt = 0; attempt < MAX_DIRECTION_ATTEMPTS && !lobe.isMirror(); ++attempt)
		{
			float3 direction = lobe.sampleDirection(getReflectionRandom(pixel, getTracedFrame(raySpacing), attempt));
			ray.directionWS = lobe.toWorld(direction);
			if (direction.y > 0.f && dot(ray.directionWS, surface.normalWS) >= MIN_RAY_ELEVATION)
			{
				ray.density = lobe.getDensity(direction);
				return ray;
			}
		}
		ray.directionWS = keepAboveSurface(mirroredWS, surface.normalWS);
		ray.density = 0.f;
		return ray;
	}
};

Reflector loadReflector(uint2 pixel)
{
	Reflector reflector;
	reflector.pixel = pixel;
	reflector.info = unpackShadingInfo(g_shadingInfo.Load(int3(pixel, 0)));
	reflector.surface = loadPixelSurface(g_pixelSurfaces, pixel);
	reflector.start = viewRay(pixel + 0.5f) * reflector.surface.viewDistance;
	reflector.mirroredWS = reflect(normalize(reflector.start), reflector.info.normalWS);
	return reflector;
}

//That a ray stands for, 0 if it was not chosen at random. It is a small part of the lobe, which would get visibly wider otherwise
float getSolidAngle(ReflectionRay ray)
{
	const float RAYS_PER_LOBE = 16.f;
	return ray.density > 0.f ? 1.f / (RAYS_PER_LOBE * ray.density) : 0.f;
}

//From maps whose texels are not larger than the ray. In the full one, single rays would meet a tiny sun
float3 getReflectedSky(ReflectionRay ray)
{
	if (g_gi.mode == GI_MODE_OFF)
	{
		return SKY_TINT * g_gi.ambient;
	}
	float texelsPerSide = sqrt(4.f * PI / max(getSolidAngle(ray), 1e-20f));
	if (g_gi.environmentType == GI_ENVIRONMENT_NONE || texelsPerSide > GI_ENVIRONMENT_FINE_SIZE)
	{
		return giEnvironment(ray.directionWS);
	}
	if (texelsPerSide < GI_ENVIRONMENT_SIZE)
	{
		return giAveragedEnvironment(ray.directionWS);
	}
	uint2 texel = min((uint2)((encodeOctahedral(ray.directionWS) * 0.5f + 0.5f) * GI_ENVIRONMENT_FINE_SIZE), GI_ENVIRONMENT_FINE_SIZE - 1);
	return g_fineEnvironment.Load(int3(texel, 0)).rgb * g_gi.environmentIntensity;
}

//The light that a pixel sends to the camera, and what reflectAdd.frag adds to it later. That part is the indirect light here, without it metals would
//look black in reflections. directionWS: of the ray that hit the surface
float3 getVisibleLight(uint2 pixel, PixelSurface surface, float3 directionWS, float maxRoughness)
{
	float3 light = g_litColor.Load(int3(pixel, 0)).rgb;
	ShadingInfo info = unpackShadingInfo(g_shadingInfo.Load(int3(pixel, 0)));
	float weight = reflectionWeight(info, maxRoughness);
	if (weight > 0.f)
	{
		light += weight * info.reflectance * getIndirectReflection(pixel, info, surface.normalWS, reflect(directionWS, info.normalWS));
	}
	return light;
}

//The same at a position on the screen, bilinear, without the pixels that show another surface. a: share of the ones that show it. position: of the
//surface, from the camera
float4 sampleVisibleLight(float2 screenPosition, float3 position, float3 normalWS, float3 directionWS, float maxRoughness)
{
	const float TOLERANCE = 1.5f; //pixels
	const float MIN_NORMAL_COSINE = 0.8f;
	float maxOffset = TOLERANCE * dot(position, -g_realtimeView.worldToView[2].xyz) / g_realtimeView.nearFar.w;
	int2 first = (int2)floor(screenPosition - 0.5f);
	float2 f = screenPosition - 0.5f - first;
	float4 sum = 0.f;
	for (uint i = 0; i < 4; ++i)
	{
		uint2 corner = uint2(i & 1, i >> 1);
		int2 pixel = clamp(first + (int2)corner, 0, (int2)g_realtimeView.renderResolution.xy - 1);
		PixelSurface surface = loadPixelSurface(g_pixelSurfaces, pixel);
		float3 offset = viewRay(pixel + 0.5f) * surface.viewDistance - position;
		bool isSameSurface = abs(dot(offset, normalWS)) < maxOffset && dot(surface.normalWS, normalWS) > MIN_NORMAL_COSINE;
		if (isSameSurface)
		{
			float2 weights = lerp(1.f - f, f, (float2)corner);
			sum += weights.x * weights.y * float4(getVisibleLight(pixel, surface, directionWS, maxRoughness), 1.f);
		}
	}
	return float4(sum.a > 0.f ? sum.rgb / sum.a : 0.f, sum.a);
}

#endif
