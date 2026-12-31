#ifndef GI_TRACING_HLSL_INCL
#define GI_TRACING_HLSL_INCL

#include "realtime/gi/giResources.hlsl"
#include "common/rayHits.hlsl"

RaytracingAccelerationStructure g_giScene : register(t78, space0);

static const float GI_MAX_RAY_LENGTH = 1e30f;

struct GIRandom
{
	uint state;

	//[0, 1)
	float next()
	{
		state = state * 747796405u + 2891336453u;
		uint word = ((state >> ((state >> 28) + 4)) ^ state) * 277803737u;
		return uintToFloat01((word >> 22) ^ word);
	}

	float2 next2()
	{
		float x = next();
		return float2(x, next());
	}
};

uint hashPixel(uint2 pixel)
{
	return hash(pixel.x | (pixel.y << 16));
}

GIRandom makeGIRandom(uint seed, uint sampleIndex)
{
	GIRandom random;
	random.state = hash(hash(seed) + sampleIndex);
	return random;
}

GIRandom makeGIRandom(uint2 pixel, uint sampleIndex)
{
	return makeGIRandom(pixel.x | (pixel.y << 16), sampleIndex);
}

//cosine distribution around the normal
float3 sampleGIDirection(float3 normalWS, float2 random)
{
	float3 local = sampleCosineWeightedHemisphere(random);
	float3 tangent;
	float3 bitangent;
	constructVectorBase(normalWS, tangent, bitangent);
	return normalize(tangent * local.x + normalWS * local.y + bitangent * local.z);
}

struct GIRayResult
{
	bool isHit;
	uint instanceIndex;
	uint primitiveIndex;
	float2 barycentrics;
	float rayLength;
};

RayDesc makeGIRay(float3 origin, float3 direction, float rayLength)
{
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = direction;
	ray.TMin = 0.f;
	ray.TMax = rayLength;
	return ray;
}

//origin: from spawnRayOrigin
GIRayResult traceGIRay(float3 origin, float3 direction)
{
	RayQuery<RAY_FLAG_NONE> query;
	query.TraceRayInline(g_giScene, RAY_FLAG_NONE, ~0, makeGIRay(origin, direction, GI_MAX_RAY_LENGTH));
	PROCEED_ALPHA_TESTED(query)

	GIRayResult result = (GIRayResult)0;
	result.isHit = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
	if (result.isHit)
	{
		result.instanceIndex = query.CommittedInstanceID();
		result.primitiveIndex = query.CommittedPrimitiveIndex();
		result.barycentrics = query.CommittedTriangleBarycentrics();
		result.rayLength = query.CommittedRayT();
	}
	return result;
}

bool isGIRayFree(float3 origin, float3 direction, float rayLength)
{
	RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
	query.TraceRayInline(g_giScene, RAY_FLAG_NONE, ~0, makeGIRay(origin, direction, rayLength));
	PROCEED_ALPHA_TESTED(query)
	return query.CommittedStatus() != COMMITTED_TRIANGLE_HIT;
}

#endif
