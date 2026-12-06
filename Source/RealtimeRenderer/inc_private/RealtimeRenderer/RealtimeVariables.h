#pragma once

#define RVARNAME_REALTIME_DEBUG_VIEW "Realtime.DebugView"
//Realtime.DebugView option index, keep in sync with RealtimeVariables.cpp and realtimeCommon.hlsl
#define REALTIME_DEBUG_VIEW_OPTION_CULL_PHASE 4
#define RVARNAME_REALTIME_CULLING_FRUSTUM "Realtime.Culling.Frustum"
#define RVARNAME_REALTIME_CULLING_MESHLET_CONE "Realtime.Culling.MeshletCone"
#define RVARNAME_REALTIME_CULLING_OCCLUSION "Realtime.Culling.Occlusion"

namespace YAPT
{
	class CRendererConfiguration;
	void registerRealtimeVariables(CRendererConfiguration& config);
}
