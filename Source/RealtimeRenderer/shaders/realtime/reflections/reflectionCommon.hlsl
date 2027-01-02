#ifndef REFLECTION_COMMON_HLSL_INCL
#define REFLECTION_COMMON_HLSL_INCL

#include "realtime/shadingTargets.hlsl"
#include "realtime/reflections/reflectionTypes.h"

//All registers of the reflections. Every number belongs to one resource, because all types share one range on Vulkan. The ones below are in
//realtime/gi/giResources.hlsl
//t109: pyramid of the nearest depths
//t110: lit color
//u111: what the rays of this frame bring to a pixel, where it is written
//t112: average over the last frames. Alpha: number of rays per frame, each counts by how well it fits
//t113: what the rays of this frame bring to a pixel. Alpha: number of rays
//u114: REFLECTION_STATS_COUNTERS counters
//u115: light of the rays, where it is written
//t116: light of the rays. Alpha: REFLECTION_SOURCE_*
//u117: packReflectionRay, where it is written
//t118: packReflectionRay
//u119: displacement of what the rays hit, where it is written
//t120: displacement of what the rays hit, see loadDisplacement. Not written in frames in which nothing moved
//u121: what a pixel reflects, where it is written
//t122: what a pixel reflects. xyz: its displacement, w: its distance from the surface, 0 without a reflection, negative without a previous position
//u123: average over the last frames, where it is written
//t124: the average up to the previous frame
//u125: packReflectionHistory, where it is written
//t126: packReflectionHistory of the previous frame
//u127: the view ReflectionHistory, where it is written
//t128: the view ReflectionHistory
//u129: rays that are ray traced, x | (y << 16) of their block. t129 where it is read
//u130: REFLECTION_RAYS_*. t130 where it is read
//u131: arguments of the dispatch over the list

//Share of the reflected light that is traced, the rest is the indirect light of the surface. The lighting pass leaves this share out, and reflectAdd.frag
//adds it. Both have to use values from the shading info, which are rounded
float reflectionWeight(ShadingInfo info, float maxRoughness)
{
	const float MIN_REFLECTANCE = 0.005f;
	float strongest = max(info.reflectance.r, max(info.reflectance.g, info.reflectance.b));
	return strongest < MIN_REFLECTANCE ? 0.f : saturate((maxRoughness - info.roughness) / max(0.2f * maxRoughness, 1e-6f));
}

//The average of (1 - cos)^5 in fresnelSchlick over the visible normals, fitted to its integral. At most 0.05 off. cosTheta: between normal and camera
float averageGrazingShare(float cosTheta, float roughness)
{
	return pow(saturate(1.f - cosTheta), 5.f * exp(-1.2f * roughness)) / (1.f + 22.f * pow(roughness, 2.45f));
}

//distance in t122 of light that belongs to the surface itself, because its rays found nothing
static const float REFLECTED_SURFACE_DISTANCE = 1e-3f;

//What a ray found, for the debug view ReflectionRays. Negative for a guess (ScreenTrace::isGuess)
static const float REFLECTION_SOURCE_NOT_TRACED = 0.f;
static const float REFLECTION_SOURCE_INDIRECT = 1.f; //the indirect light of the surface. Up to 2 for the share that comes from the screen
static const float REFLECTION_SOURCE_SCREEN = 2.f;
static const float REFLECTION_SOURCE_SKY = 3.f;
//ray traced, never a guess
static const float REFLECTION_SOURCE_RAY_SCREEN = 4.f; //the lit color of a surface that the camera sees too
static const float REFLECTION_SOURCE_RAY_CACHE = 5.f; //light from the world cache
static const float REFLECTION_SOURCE_RAY_UNKNOWN = 6.f; //the cache has no light there yet

float3 getReflectionSourceColor(float source)
{
	float type = abs(source);
	if (type < REFLECTION_SOURCE_INDIRECT)
	{
		return 0.05f;
	}
	if (type > REFLECTION_SOURCE_SKY)
	{
		return type == REFLECTION_SOURCE_RAY_SCREEN ? float3(0.f, 1.f, 1.f) : type == REFLECTION_SOURCE_RAY_CACHE ? float3(1.f, 0.f, 1.f) : 1.f;
	}
	float3 color = type > REFLECTION_SOURCE_SCREEN ? float3(0.f, 0.f, 1.f) : lerp(float3(1.f, 0.f, 0.f), float3(0.f, 1.f, 0.f), type - REFLECTION_SOURCE_INDIRECT);
	return source < 0.f ? 0.25f * color : color;
}

#endif
