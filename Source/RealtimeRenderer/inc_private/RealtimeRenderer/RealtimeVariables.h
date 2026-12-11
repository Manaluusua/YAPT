#pragma once

#define RVARNAME_REALTIME_DEBUG_VIEW "Realtime.DebugView"
//Realtime.DebugView option indices, keep in sync with RealtimeVariables.cpp and realtimeCommon.hlsl
#define REALTIME_DEBUG_VIEW_OPTION_LIT 0
#define REALTIME_DEBUG_VIEW_OPTION_CULL_PHASE 5
#define REALTIME_DEBUG_VIEW_OPTION_LIGHT_COUNT 6
#define RVARNAME_REALTIME_CULLING_FRUSTUM "Realtime.Culling.Frustum"
#define RVARNAME_REALTIME_CULLING_MESHLET_CONE "Realtime.Culling.MeshletCone"
#define RVARNAME_REALTIME_CULLING_OCCLUSION "Realtime.Culling.Occlusion"
//point and spot lights culled against the frustum and the depth pyramid of the view, directional lights are always visible
#define RVARNAME_REALTIME_LIGHTS_CULLING "Realtime.Lights.Culling"
//point and spot light range: the distance where the light's irradiance falls below this
#define RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF "Realtime.Lights.LuminanceCutoff"
//constant ambient light, scaled by the material's occlusion
#define RVARNAME_REALTIME_LIGHTING_AMBIENT "Realtime.Lighting.Ambient"

namespace YAPT
{
	class CRendererConfiguration;
	void registerRealtimeVariables(CRendererConfiguration& config);
}
