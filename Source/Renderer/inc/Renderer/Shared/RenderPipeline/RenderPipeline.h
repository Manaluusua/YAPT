#ifndef YAPT_SHARED_RENDERPIPELINE_H
#define YAPT_SHARED_RENDERPIPELINE_H

#include <Gfx/GfxApi.h>
#include <Common/JobScheduler.h>
#include <Renderer/Shared/RenderPipeline/CommandBufferList.h>

namespace YAPT
{
	class RenderStage;
	class CRenderer;
	class RenderPipeline
	{
	public:

		enum class NamedRenderPipelineTexture
		{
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
			SwapChainHandle swapChain;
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

		virtual ~RenderPipeline() {}

		virtual void initialize(const InitializeContext& cntx) = 0;
		virtual void shutdown() = 0;
		virtual JobHandle prepare(const PrepareContext& cntx) = 0;
		virtual JobHandle update(const UpdateContext& cntx) = 0;
		virtual void prepareExecute(const ExecuteContext& cntx) = 0;
		virtual void execute(const ExecuteContext& cntx, ExecuteOutput& output) = 0;
		virtual void afterSubmit() = 0;
		
		virtual TextureHandle getNamedResource(NamedRenderPipelineTexture tex) { return YAPT_NULL_HANDLE; };
		virtual BufferHandle getNamedResource(NamedRenderPipelineBuffer buff) { return YAPT_NULL_HANDLE; };
	};
}
#endif