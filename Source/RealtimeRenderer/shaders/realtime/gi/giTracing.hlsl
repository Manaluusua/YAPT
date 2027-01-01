#ifndef GI_TRACING_HLSL_INCL
#define GI_TRACING_HLSL_INCL

#include "realtime/gi/giResources.hlsl"
#include "common/rayHits.hlsl"
#include "realtime/motion.hlsl"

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

bool isInstanceMoving(uint instanceIndex)
{
	if ((loadMotionWord(instanceIndex) & (MOTION_RECORD_MASK | MOTION_NO_PREVIOUS)) != 0)
	{
		return true;
	}
	MeshEntryGPU meshEntry = getMeshEntry(getMaterialAndMeshIndicesForInstance(instanceIndex).y);
	return meshEntry.poseSlot != 0 && g_realtimeView.history.y - meshEntry.skinnedFrame < GI_MOVING_POSE_FRAMES;
}

//How many of the rays of an update hit something that moves. The light that they bring is soon outdated
struct GIMovingHits
{
	uint rays;
	uint hits;

	void add(bool isMoving)
	{
		++rays;
		hits += isMoving ? 1 : 0;
	}

	float getShare()
	{
		return hits / max((float)rays, 1.f);
	}
};

struct GIRayResult
{
	bool isHit;
	uint instanceIndex;
	uint primitiveIndex;
	float2 barycentrics;
	float rayLength;
};

//Moves the start of a ray away from its surface. The offset of spawnRayOrigin is too small on large triangles in planes like y = 0, rays would hit
//them again. A TMin like in the path tracer would let light through thin walls at their edges, because it also skips what is next to the start
float3 spawnGIRayOrigin(float3 positionWS, float3 triangleNormalWS, float3 directionWS)
{
	//the first is enough for triangles of a kilometer, the second for the precision of positions far from the origin
	const float MIN_OFFSET = 1.f / 4096.f;
	const float RELATIVE_OFFSET = 1.f / 65536.f;
	float3 size = abs(positionWS);
	float offset = max(MIN_OFFSET, RELATIVE_OFFSET * max(size.x, max(size.y, size.z)));
	return positionWS + triangleNormalWS * (dot(directionWS, triangleNormalWS) < 0.f ? -offset : offset);
}

RayDesc makeGIRay(float3 origin, float3 direction, float rayLength)
{
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = direction;
	ray.TMin = 0.f;
	ray.TMax = rayLength;
	return ray;
}

//origin: from spawnGIRayOrigin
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

bool isGIRayFree(float3 origin, float3 direction, float rayLength, inout GIMovingHits movingHits)
{
	RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
	query.TraceRayInline(g_giScene, RAY_FLAG_NONE, ~0, makeGIRay(origin, direction, rayLength));
	PROCEED_ALPHA_TESTED(query)
	bool isFree = query.CommittedStatus() != COMMITTED_TRIANGLE_HIT;
	movingHits.add(!isFree && isInstanceMoving(query.CommittedInstanceID()));
	return isFree;
}

#endif
