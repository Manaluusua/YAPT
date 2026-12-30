#ifndef REALTIME_MOTION_HLSL_INCL
#define REALTIME_MOTION_HLSL_INCL

#include "realtime/reprojection.hlsl"

//keep in sync with RealtimeInstanceMotion.h
struct ObjectMotionGPU
{
	float4 previousMinusCurrent[3]; //rows of the previous object to world matrix minus the current one
	int meshEntryDelta; //first mesh entry in the previous frame minus the current one
	uint pad[3];
};

StructuredBuffer<uint> g_instanceMotion : register(t65, space0); //MOTION_*
StructuredBuffer<ObjectMotionGPU> g_objectMotion : register(t66, space0);

uint loadMotionWord(uint instanceIndex)
{
	return haveSurfacesMoved() ? g_instanceMotion[instanceIndex] : 0;
}

ObjectMotionGPU loadObjectMotion(uint word)
{
	ObjectMotionGPU record = (ObjectMotionGPU)0;
	if ((word & MOTION_RECORD_MASK) != 0)
	{
		record = g_objectMotion[(word & MOTION_RECORD_MASK) - 1];
	}
	return record;
}

//the positions that an instance showed in the previous frame, packed like MeshEntryGPU::positionBuffer. meshEntry: the current one
uint2 previousPositionBuffer(uint instanceIndex, ObjectMotionGPU record, out MeshEntryGPU meshEntry)
{
	uint entryIndex = getMaterialAndMeshIndicesForInstance(instanceIndex).y;
	meshEntry = getMeshEntry(entryIndex);
	MeshEntryGPU previousEntry = getMeshEntry(entryIndex + record.meshEntryDelta);
	return previousEntry.skinnedFrame == g_realtimeView.history.y ? previousEntry.previousPositionBuffer : previousEntry.positionBuffer;
}

//false: surfaceDisplacement needs no triangle for this instance
bool isSurfaceDeforming(uint instanceIndex)
{
	uint word = loadMotionWord(instanceIndex);
	if ((word & MOTION_DEFORMS) == 0)
	{
		return false;
	}
	MeshEntryGPU meshEntry;
	uint2 previousPositions = previousPositionBuffer(instanceIndex, loadObjectMotion(word), meshEntry);
	return any(previousPositions != meshEntry.positionBuffer);
}

//of any point on an instance: previous minus current world position. false: the point has no previous position.
//primitiveIndex, barycentrics: only used when isSurfaceDeforming, the weights of the triangle's vertices in index buffer order.
//A ray query returns the last two of them
bool surfaceDisplacement(uint instanceIndex, uint primitiveIndex, float3 barycentrics, float3 positionWS, out float3 displacement)
{
	displacement = 0.f;
	uint word = loadMotionWord(instanceIndex);
	if (word == 0 || (word & MOTION_NO_PREVIOUS) != 0)
	{
		return word == 0;
	}

	ObjectMotionGPU record = loadObjectMotion(word);
	RenderObjectTransformDataGPU transform = getTransformDataForInstance(instanceIndex);
	float3 previousOS = mul(transform.getWorldToObj(), float4(positionWS, 1.f));
	if ((word & MOTION_DEFORMS) != 0)
	{
		MeshEntryGPU meshEntry;
		uint2 previousPositions = previousPositionBuffer(instanceIndex, record, meshEntry);
		if (any(previousPositions != meshEntry.positionBuffer))
		{
			uint3 indices = fetchIndices(meshEntry.indexBuffer, primitiveIndex);
			previousOS = fetchMeshPosition(previousPositions, indices, barycentrics);
			displacement = mul((float3x3)transform.getObjToWorld(), previousOS - fetchMeshPosition(meshEntry.positionBuffer, indices, barycentrics));
		}
	}
	displacement += mul(float3x4(record.previousMinusCurrent[0], record.previousMinusCurrent[1], record.previousMinusCurrent[2]), float4(previousOS, 1.f));
	return all(abs(displacement) < MOTION_MAX_DISPLACEMENT); //also false for NaN
}

#endif
