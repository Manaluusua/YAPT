#include "BPTShared.hlsl"
#include "hitShadersCommon.hlsl"
#include "payload.hlsl"
#ifdef ENABLE_NEE
#include "lightSampling.hlsl"
#endif

SpectralSamples ToSpectralSamples(float3 color)
{
	SpectralSamples s;
	s.setFromRGBUnbounded(color);
	return s;
}

[shader("miss")]
void rayMissEnvironment(inout Payload payload)
{
	
    if (payload.pathLength == 0)
    {
        writeEmptyMaterialParamsForFirstBounce(DispatchRaysIndex().xy, g_MaterialParamsOutput0, g_MaterialParamsOutput1);
    }
	
    g_spectralMainSampleWavelength = payload.sampledWavelength;
	
    float4 color = getSkyBoxColor(WorldRayDirection(), g_envType, g_envTexIndex) * g_envIntensityScale;
#ifdef WHITE_FURNACE_TEST
	payload.totalLight = payload.totalLight + payload.throughput * ToSpectralSamples(float3(1,1,1));
#else
    float wMIS = 1.f;
#ifdef ENABLE_NEE
    if (payload.pdfThisRay > 0 && !payload.hasFlags(RAYSTATE_FLAGS_SAMPLED_FROM_DELTA_DISTRIBUTION))
    {
        wMIS = weightMIS(payload.pdfThisRay, environmentSelectionPDF() * pdfEnvironmentDirection(WorldRayDirection()));
    }
#endif
	payload.totalLight = payload.totalLight + payload.throughput * ToSpectralSamples(color.xyz) * wMIS;
#endif
	//payload.totalLight += payload.throughput * color.a * (rayDir * 0.5 + 0.5) * 0.2 + 0.9;
	payload.rayState = RAY_STATE_TERMINATED; //terminate ray
}
