#include <RealtimeRenderer/RealtimeRendererModule.h>
#include <RealtimeRenderer/RealtimePipeline.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/ShaderLibrary.h>
#include <Common/CommonUtilities.h>

namespace YAPT
{
	namespace
	{
		//relative to the working directory, the build copies the shaders there
		const char* SHADER_ROOT = "shaders/RealtimeRenderer";

		const char* const REALTIME_VARIABLES[] = { "Realtime", "Culling", "_DEBUG.Culling", "_DEBUG.Shadows", "_DEBUG.Motion", "_DEBUG.GI", "_DEBUG.Reflections" };

		RenderPipeline* createRealtimePipeline(void*)
		{
			return new RealtimePipeline();
		}
	}

	bool loadRealtimeModule(Renderer* renderer)
	{
		//CRenderer is the only implementation, the modules are built without RTTI
		CRenderer* r = static_cast<CRenderer*>(renderer);

		registerRealtimeVariables(r->getConcreteRendererConfiguration());

		ShaderLibrary* shaders = r->getShaderLibrary();
		if (!shaders->loadPipelineDefinitions("realtimePipelineDefinitions.json", SHADER_ROOT))
		{
			return false;
		}

		return renderer->registerRenderPipelineType("Realtime (WIP)", createRealtimePipeline, nullptr, REALTIME_VARIABLES, countOf(REALTIME_VARIABLES));
	}
}
