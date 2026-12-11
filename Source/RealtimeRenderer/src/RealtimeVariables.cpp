#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRendererConfiguration.h>

namespace YAPT
{
	void registerRealtimeVariables(CRendererConfiguration& config)
	{
		const char* const debugViews[] = { "Lit", "Instances", "Meshlets", "Depth", "DepthPyramid", "CullPhase", "LightCount" };
		config.registerOptions(RVARNAME_REALTIME_DEBUG_VIEW, 0, debugViews);

		const char* const offOn[] = { "OFF", "ON" };
		config.registerOptions(RVARNAME_REALTIME_CULLING_FRUSTUM, 1, offOn);
		config.registerOptions(RVARNAME_REALTIME_CULLING_MESHLET_CONE, 1, offOn);
		config.registerOptions(RVARNAME_REALTIME_CULLING_OCCLUSION, 1, offOn);

		config.registerOptions(RVARNAME_REALTIME_LIGHTS_CULLING, 1, offOn);
		config.registerFloat(RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF, 0.01f, 1e-5f, 10.f);
		config.registerFloat(RVARNAME_REALTIME_LIGHTING_AMBIENT, 0.05f, 0.f, 10.f);
	}
}
