#pragma once

#define RVARNAME_REALTIME_DEBUG_VIEW "Realtime.DebugView"
#define RVARNAME_REALTIME_CULLING_FRUSTUM "Realtime.Culling.Frustum"
#define RVARNAME_REALTIME_CULLING_MESHLET_CONE "Realtime.Culling.MeshletCone"

namespace YAPT
{
	class CRendererConfiguration;
	void registerRealtimeVariables(CRendererConfiguration& config);
}
