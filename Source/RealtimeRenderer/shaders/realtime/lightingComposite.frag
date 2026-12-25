#include "realtimeCommon.hlsl"
#include "shadingTargets.hlsl"

//keep in sync with LightingCompositeStage::PushConstants
struct CompositePushConstants
{
	uint debugView; //Realtime.DebugView
	uint subsurfaceEnabled;
};
PUSH_CONSTANTS_DECLARE(CompositePushConstants, g_composite);

Texture2D<float4> g_diffuse : register(t1, space0);
Texture2D<float4> g_specular : register(t2, space0);
Texture2D<uint2> g_shadingInfo : register(t5, space0);
Texture2D<float4> g_scatteredDiffuse : register(t10, space0); //only written where there is a subsurface id

struct Input
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD0;
};

float4 main(Input input) : SV_TARGET
{
	int3 pixel = int3(input.pos.xy, 0);
	ShadingInfo info = unpackShadingInfo(g_shadingInfo.Load(pixel));
	bool scattered = g_composite.subsurfaceEnabled != 0 && info.subsurfaceId != 0;
	float3 diffuse = scattered ? g_scatteredDiffuse.Load(pixel).rgb : g_diffuse.Load(pixel).rgb;
	float3 specular = g_specular.Load(pixel).rgb;
	if (g_composite.debugView == REALTIME_DEBUG_VIEW_DIFFUSE_LIGHTING)
	{
		return float4(diffuse, 1.f);
	}
	if (g_composite.debugView == REALTIME_DEBUG_VIEW_SPECULAR)
	{
		return float4(specular, 1.f);
	}
	return float4(specular + info.albedo * info.diffuseWeight * diffuse, 1.f);
}
