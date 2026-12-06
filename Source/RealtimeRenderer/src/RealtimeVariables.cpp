#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRendererConfiguration.h>

namespace YAPT
{
	void registerRealtimeVariables(CRendererConfiguration& config)
	{
		const char* const debugViews[] = { "Instances", "Meshlets", "Depth", "DepthPyramid", "CullPhase" };
		config.registerOptions(RVARNAME_REALTIME_DEBUG_VIEW, 0, debugViews);

		const char* const offOn[] = { "OFF", "ON" };
		config.registerOptions(RVARNAME_REALTIME_CULLING_FRUSTUM, 1, offOn);
		config.registerOptions(RVARNAME_REALTIME_CULLING_MESHLET_CONE, 1, offOn);
		config.registerOptions(RVARNAME_REALTIME_CULLING_OCCLUSION, 1, offOn);
	}
}
