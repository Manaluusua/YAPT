#ifndef GI_LIGHTS_HLSL_INCL
#define GI_LIGHTS_HLSL_INCL

#include "realtime/gi/lightTree.hlsl"
#include "realtime/realtimeLights.hlsl"

//The light that arrives directly from lights at a point on a surface, as light values. Every function here picks a light by its brightness
//at the point and tests it with a ray, which is added to movingHits

StructuredBuffer<RealtimeLightGPU> g_realtimeLights : register(t5, space0);

struct GISurface
{
	float3 positionWS;
	float3 normalWS;
	float3 triangleNormalWS;
};

GISurface makeGISurface(float3 positionWS, float3 normalWS, float3 triangleNormalWS)
{
	GISurface surface;
	surface.positionWS = positionWS;
	surface.normalWS = normalWS;
	surface.triangleNormalWS = triangleNormalWS;
	return surface;
}

//0 below the surface
float calculateReceivedCosine(GISurface surface, float3 toLightWS)
{
	return dot(surface.triangleNormalWS, toLightWS) > 0.f ? max(dot(surface.normalWS, toLightWS), 0.f) : 0.f;
}

//Emissive meshes are either sampled or found by rays, never both: a ray ignores the emission of what it hits if this returns true for
//where it started. Small ones are sampled, because rays hardly ever hit them. emitterLimit: the largest radius, relative to the distance
bool isSampledEmitter(uint instanceIndex, float3 startWS, float emitterLimit)
{
	MeshEntryGPU meshEntry = getMeshEntry(getMaterialAndMeshIndicesForInstance(instanceIndex).y);
	float3x4 objToWorld = getTransformDataForInstance(instanceIndex).getObjToWorld();
	float3 centerWS = mul(objToWorld, float4(0.5f * (meshEntry.boundsMin + meshEntry.boundsMax), 1.f));
	float3x3 axes = transpose((float3x3)objToWorld);
	float scale = sqrt(max(dot(axes[0], axes[0]), max(dot(axes[1], axes[1]), dot(axes[2], axes[2]))));
	return 0.5f * distance(meshEntry.boundsMin, meshEntry.boundsMax) * scale < emitterLimit * distance(centerWS, startWS);
}

//keeps one of the added lights, each with a chance in proportion to its brightness
struct GILightPick
{
	float3 light;
	float brightness;
	float brightnessSum;

	bool add(float3 newLight, inout GIRandom random)
	{
		float newBrightness = giBrightness(newLight);
		brightnessSum += newBrightness;
		if (random.next() * brightnessSum >= newBrightness)
		{
			return false;
		}
		light = newLight;
		brightness = newBrightness;
		return true;
	}

	//what all added lights bring on average
	float3 getLight()
	{
		return brightness > 0.f ? light * (brightnessSum / brightness) : 0.f;
	}
};

float3 calculateGIPunctualLight(uint lightIndex, GISurface surface)
{
	RealtimeLightIncidence incidence = evaluateRealtimeLight(g_realtimeLights[lightIndex], surface.positionWS);
	return incidence.irradiance * (calculateReceivedCosine(surface, incidence.toLightWS) * INVPI);
}

float3 testGIPunctualLight(GILightPick pick, uint lightIndex, GISurface surface, inout GIMovingHits movingHits)
{
	if (pick.brightness <= 0.f)
	{
		return 0.f;
	}
	RealtimeLightGPU light = g_realtimeLights[lightIndex];
	if ((light.flags & REALTIME_LIGHT_FLAG_CAST_SHADOW) != 0)
	{
		float3 toLightWS = evaluateRealtimeLight(light, surface.positionWS).toLightWS;
		float rayLength = light.type == LIGHT_TYPE_DIRECTIONAL ? GI_MAX_RAY_LENGTH : distance(light.positionRange.xyz, surface.positionWS);
		if (!isGIRayFree(spawnGIRayOrigin(surface.positionWS, surface.triangleNormalWS, toLightWS), toLightWS, rayLength, movingHits))
		{
			return 0.f;
		}
	}
	return pick.getLight();
}

//point and spot lights
float3 sampleGIPunctualLights(GISurface surface, inout GIRandom random, inout GIMovingHits movingHits)
{
	LightTree tree = getPunctualLightTree();
	bool comparesAll = tree.lightCount <= GI_LIGHT_CANDIDATES;
	uint candidateCount = comparesAll ? tree.lightCount : GI_LIGHT_CANDIDATES;
	GILightPick pick = (GILightPick)0;
	uint pickedIndex = 0;
	for (uint i = 0; i < candidateCount; ++i)
	{
		LightTreePick candidate;
		candidate.light = tree.firstLight + i;
		candidate.probability = 1.f;
		if (!comparesAll)
		{
			candidate = pickFromLightTree(tree, surface.positionWS, random);
			candidate.probability *= candidateCount;
		}
		if (candidate.probability > 0.f)
		{
			uint lightIndex = g_giLightIndices[candidate.light];
			if (pick.add(calculateGIPunctualLight(lightIndex, surface) / candidate.probability, random))
			{
				pickedIndex = lightIndex;
			}
		}
	}
	return testGIPunctualLight(pick, pickedIndex, surface, movingHits);
}

float3 sampleGIDirectionalLights(GISurface surface, inout GIRandom random, inout GIMovingHits movingHits)
{
	GILightPick pick = (GILightPick)0;
	uint pickedIndex = 0;
	for (uint i = 0; i < g_gi.directionalLightCount; ++i)
	{
		uint lightIndex = g_giLightIndices[g_gi.punctualLightCount + i];
		if (pick.add(calculateGIPunctualLight(lightIndex, surface), random))
		{
			pickedIndex = lightIndex;
		}
	}
	return testGIPunctualLight(pick, pickedIndex, surface, movingHits);
}

struct EmitterPoint
{
	uint primitiveIndex;
	float2 barycentrics;
	float3 positionWS;
	float density; //points per area in world space
};

//evenly spread over the area of a random triangle
EmitterPoint pickEmitterPoint(uint instanceIndex, inout GIRandom random)
{
	MeshEntryGPU meshEntry = getMeshEntry(getMaterialAndMeshIndicesForInstance(instanceIndex).y);
	uint triangleCount = meshEntry.indexCount / 3;

	EmitterPoint result;
	result.primitiveIndex = min((uint)(random.next() * triangleCount), triangleCount - 1);
	result.barycentrics = random.next2();
	if (result.barycentrics.x + result.barycentrics.y > 1.f)
	{
		result.barycentrics = 1.f - result.barycentrics;
	}

	float3 p0;
	float3 p1;
	float3 p2;
	fetchMeshPositions(meshEntry.positionBuffer, fetchIndices(meshEntry.indexBuffer, result.primitiveIndex), p0, p1, p2);
	float3x4 objToWorld = getTransformDataForInstance(instanceIndex).getObjToWorld();
	float3 edge1 = p1 - p0;
	float3 edge2 = p2 - p0;
	result.positionWS = mul(objToWorld, float4(p0 + result.barycentrics.x * edge1 + result.barycentrics.y * edge2, 1.f));
	float area = 0.5f * length(cross(mul((float3x3)objToWorld, edge1), mul((float3x3)objToWorld, edge2)));
	result.density = 1.f / max(triangleCount * area, 1e-20f);
	return result;
}

//the emissive meshes for which isSampledEmitter returns true at the surface. toEmitterWS: where the light comes from, if there is any
float3 sampleGIEmitters(GISurface surface, float emitterLimit, inout GIRandom random, inout GIMovingHits movingHits, out float3 toEmitterWS)
{
	toEmitterWS = surface.normalWS;
	LightTree tree = getEmitterTree(emitterLimit);
	if (tree.lightCount == 0)
	{
		return 0.f;
	}

	GILightPick pick = (GILightPick)0;
	float3 targetWS = 0.f;
	for (uint i = 0; i < GI_LIGHT_CANDIDATES; ++i)
	{
		LightTreePick candidate = pickFromLightTree(tree, surface.positionWS, random);
		if (candidate.probability <= 0.f)
		{
			continue;
		}
		uint instanceIndex = g_giLightIndices[candidate.light];
		if (!isSampledEmitter(instanceIndex, surface.positionWS, emitterLimit))
		{
			continue;
		}
		EmitterPoint emitterPoint = pickEmitterPoint(instanceIndex, random);
		float3 toPoint = emitterPoint.positionWS - surface.positionWS;
		float distanceSqr = max(dot(toPoint, toPoint), 1e-12f);
		float3 toPointWS = toPoint / sqrt(distanceSqr);
		float receivedCosine = calculateReceivedCosine(surface, toPointWS);
		if (receivedCosine <= 0.f || !alphaTestPasses(instanceIndex, emitterPoint.primitiveIndex, emitterPoint.barycentrics))
		{
			continue;
		}
		RayHit hit = fetchRayHit(instanceIndex, emitterPoint.primitiveIndex, emitterPoint.barycentrics, toPointWS, 0.f);
		float solidAngle = saturate(dot(hit.triangleNormalWS, -toPointWS)) / (distanceSqr * emitterPoint.density);
		float3 light = hit.emission * (solidAngle * receivedCosine * INVPI / (candidate.probability * GI_LIGHT_CANDIDATES));
		if (pick.add(light, random))
		{
			toEmitterWS = toPointWS;
			targetWS = spawnGIRayOrigin(hit.positionWS, hit.triangleNormalWS, -toPointWS);
		}
	}
	if (pick.brightness <= 0.f)
	{
		return 0.f;
	}

	float3 originWS = spawnGIRayOrigin(surface.positionWS, surface.triangleNormalWS, toEmitterWS);
	float3 toTarget = targetWS - originWS;
	float rayLength = length(toTarget);
	return isGIRayFree(originWS, toTarget / rayLength, rayLength, movingHits) ? pick.getLight() : 0.f;
}

#endif
