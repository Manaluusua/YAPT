#ifndef REALTIME_MOTION_HLSL_INCL
#define REALTIME_MOTION_HLSL_INCL

#include "realtime/reprojection.hlsl"

//keep in sync with RealtimeInstanceMotion.h
struct ObjectMotionGPU
{
	float4 previousMinusCurrent[3]; //rows of the previous object to world matrix minus the current one
};

StructuredBuffer<uint> g_instanceMotion : register(t65, space0); //MOTION_*
StructuredBuffer<ObjectMotionGPU> g_objectMotion : register(t66, space0);

//of any point on an instance: previous minus current world position. false: the point has no previous position
bool surfaceDisplacement(uint instanceIndex, float3 positionWS, out float3 displacement)
{
	displacement = 0.f;
	uint word = haveSurfacesMoved() ? g_instanceMotion[instanceIndex] : 0;
	if (word == 0 || (word & MOTION_NO_PREVIOUS) != 0)
	{
		return word == 0;
	}

	ObjectMotionGPU record = g_objectMotion[(word & MOTION_RECORD_MASK) - 1];
	float3 positionOS = mul(getTransformDataForInstance(instanceIndex).getWorldToObj(), float4(positionWS, 1.f));
	displacement = mul(float3x4(record.previousMinusCurrent[0], record.previousMinusCurrent[1], record.previousMinusCurrent[2]), float4(positionOS, 1.f));
	return all(abs(displacement) < MOTION_MAX_DISPLACEMENT); //also false for NaN
}

#endif
