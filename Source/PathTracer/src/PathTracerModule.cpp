#include <PathTracer/PathTracerModule.h>
#include <PathTracer/PathTracerPipeline.h>
#include <PathTracer/PathTracerVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/ShaderLibrary.h>
#include <Common/CommonUtilities.h>
#include <stdint.h>

namespace YAPT
{
	namespace
	{
		//relative to the working directory, the build copies the shaders there
		const char* SHADER_ROOT = "shaders/PathTracer";

		const char* const BPT_VARIABLES[] = { "Camera", "Denoise", "Firefly", "_DEBUG.Accumulation" };
		const char* const BDPT_VARIABLES[] = { "Camera", "Denoise", "Firefly", "_DEBUG.Accumulation", "_DEBUG.BDPT" };

		RenderPipeline* createPathTracerPipeline(void* userData)
		{
			return new PathTracerPipeline((PathTraceStage::PathIntegratorType)(uintptr_t)userData);
		}
	}

	bool loadPathTracerModule(Renderer* renderer)
	{
		//CRenderer is the only implementation, the modules are built without RTTI
		CRenderer* r = static_cast<CRenderer*>(renderer);

		registerPathTracerVariables(r->getConcreteRendererConfiguration());

		if (!r->getShaderLibrary()->loadPipelineDefinitions("pathTracerPipelineDefinitions.json", SHADER_ROOT))
		{
			return false;
		}

		bool registered = renderer->registerRenderPipelineType("BPT", createPathTracerPipeline, (void*)(uintptr_t)PathTraceStage::PathIntegratorType::BACKWARDS, BPT_VARIABLES, countOf(BPT_VARIABLES));
		registered = renderer->registerRenderPipelineType("BPT_WITH_NEE", createPathTracerPipeline, (void*)(uintptr_t)PathTraceStage::PathIntegratorType::BACKWARDS_WITH_NEE, BPT_VARIABLES, countOf(BPT_VARIABLES)) && registered;
		registered = renderer->registerRenderPipelineType("BDPT", createPathTracerPipeline, (void*)(uintptr_t)PathTraceStage::PathIntegratorType::BIDIRECTIONAL, BDPT_VARIABLES, countOf(BDPT_VARIABLES)) && registered;
		return registered;
	}
}
