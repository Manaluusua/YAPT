#include <RealtimeRenderer/RealtimeRendererModule.h>
#include <RealtimeRenderer/RealtimePipeline.h>
#include <RealtimeRenderer/DebugDrawPipeline.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/ShaderLibrary.h>

namespace YAPT
{
	namespace
	{
		//relative to the working directory, the build copies the shaders there
		const char* SHADER_ROOT = "shaders/RealtimeRenderer";

		RenderPipeline* createDebugDrawPipeline(void*)
		{
			return new DebugDrawPipeline();
		}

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
		if (!shaders->loadPipelineDefinitions("toolsPipelineDefinitions.json", SHADER_ROOT) || !shaders->loadPipelineDefinitions("realtimePipelineDefinitions.json", SHADER_ROOT))
		{
			return false;
		}

		//the debug views don't have their modes wired up yet, all three draw the same
		bool registered = renderer->registerRenderPipelineType("DBG_Normals", createDebugDrawPipeline, nullptr);
		registered = renderer->registerRenderPipelineType("DBG_Tangents", createDebugDrawPipeline, nullptr) && registered;
		registered = renderer->registerRenderPipelineType("DBG_UV", createDebugDrawPipeline, nullptr) && registered;
		registered = renderer->registerRenderPipelineType("Realtime (WIP)", createRealtimePipeline, nullptr) && registered;
		return registered;
	}
}
