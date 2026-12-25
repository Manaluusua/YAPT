#ifdef REALTIME_DEBUG_CULL_PHASE
#include "realtimeCommon.hlsl"

//keep in sync with DeferredMaterialsStage::DrawPhaseConstants
struct RealtimeDrawPhase
{
	uint phase; //1 or 2
	uint3 pad;
};
ConstantBuffer<RealtimeDrawPhase> g_drawPhase : register(b1, space0);
#endif

struct Input
{
	float4 position : SV_Position;
	nointerpolation uint instanceIndex : TEXCOORD0;
	nointerpolation uint primitiveIndex : TEXCOORD1;
	float2 uv : TEXCOORD2;
};

uint4 main(Input input) : SV_Target0
{
	uint instance = input.instanceIndex + 1;
#ifdef REALTIME_DEBUG_CULL_PHASE
	if (g_drawPhase.phase == 2)
	{
		instance |= REALTIME_CULL_PHASE2_BIT;
	}
#endif
	return uint4(instance, input.primitiveIndex, asuint(input.uv.x), asuint(input.uv.y));
}
