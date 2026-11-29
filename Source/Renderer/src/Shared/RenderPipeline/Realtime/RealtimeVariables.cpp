#include <Renderer/Shared/RenderPipeline/Realtime/RealtimeVariables.h>
#include <Renderer/Shared/CRendererConfiguration.h>

namespace YAPT
{
	void registerRealtimeVariables(CRendererConfiguration& config)
	{
		const char* const debugViews[] = { "Instances", "Meshlets" };
		config.registerOptions(RVARNAME_REALTIME_DEBUG_VIEW, 0, debugViews);
	}
}
