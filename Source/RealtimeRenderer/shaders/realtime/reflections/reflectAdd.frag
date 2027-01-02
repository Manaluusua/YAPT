#include "realtime/realtimeCommon.hlsl"
#include "realtime/reflections/reflectionCommon.hlsl"

//keep in sync with ReflectionStage::AddPushConstants
struct ReflectAddPushConstants
{
	float maxRoughness; //Realtime.Reflections.MaxRoughness
};
PUSH_CONSTANTS_DECLARE(ReflectAddPushConstants, g_add);

Texture2D<uint4> g_shadingInfo : register(t5, space0);
Texture2D<float4> g_reflection : register(t112, space0);

struct Input
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD0;
};

//blended additively over the lit color
float4 main(Input input) : SV_TARGET
{
	int3 pixel = int3(input.pos.xy, 0);
	ShadingInfo info = unpackShadingInfo(g_shadingInfo.Load(pixel));
	float weight = reflectionWeight(info, g_add.maxRoughness);
	return weight > 0.f ? float4(weight * info.reflectance * g_reflection.Load(pixel).rgb, 0.f) : 0.f;
}
