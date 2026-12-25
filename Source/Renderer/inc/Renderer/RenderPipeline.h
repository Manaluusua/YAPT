#ifndef YAPT_RENDERPIPELINE_H
#define YAPT_RENDERPIPELINE_H

#include <Gfx/GfxApi.h>
#include <Common/JobScheduler.h>
#include <Common/RCObject.h>
#include <Renderer/Shared/RenderPipeline/CommandBufferList.h>

namespace YAPT
{
	class CRenderer;

	//created through Renderer::createRenderPipeline and queued every frame with Renderer::queueRenderPipeline.
	//the renderer initializes it the first time it is queued and shuts it down once no references outside the renderer are left
	class RenderPipeline : public RCObject
	{
	public:

		enum class NamedRenderPipelineTexture
		{
			//output of the pipeline, RGBA8_SRGB at render resolution
			FinalColor
		};

		enum class NamedRenderPipelineBuffer
		{
			
		};

		struct InitializeContext
		{
			CRenderer* renderer;
		};

		struct PrepareContext
		{
			JobScheduler* prepareTasksPool;
			size_t renderWidth;
			size_t renderHeight;
		};

		struct UpdateContext
		{
			JobScheduler* updateTasksPool;
		};

		struct ExecuteContext
		{
			JobScheduler* executeTasksPool;
		};

		struct ExecuteOutput
		{
			CommandBufferList commandBuffers;
		};

		virtual void initialize(const InitializeContext& cntx) = 0;
		virtual void shutdown() = 0;
		virtual JobHandle prepare(const PrepareContext& cntx) = 0;
		virtual JobHandle update(const UpdateContext& cntx) = 0;
		virtual void prepareExecute(const ExecuteContext& cntx) = 0;
		virtual void execute(const ExecuteContext& cntx, ExecuteOutput& output) = 0;
		virtual void afterSubmit() = 0;
		
		virtual TextureHandle getNamedResource(NamedRenderPipelineTexture tex) { return YAPT_NULL_HANDLE; };
		virtual BufferHandle getNamedResource(NamedRenderPipelineBuffer buff) { return YAPT_NULL_HANDLE; };

	protected:
		virtual ~RenderPipeline() {}
	};

	struct RenderPipelineQueueParams
	{
		//pipelines run in ascending order, equal orders keep the queueing order
		int32_t order = 0;
		//the output pipeline's FinalColor is presented and read back, the last one queued as output wins
		bool isOutput = false;
	};

	typedef RenderPipeline* (*RenderPipelineFactoryFn)(void* userData);
}
#endif
