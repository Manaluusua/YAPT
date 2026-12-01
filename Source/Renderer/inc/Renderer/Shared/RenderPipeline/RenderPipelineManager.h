#pragma once

#include <Renderer/RenderPipeline.h>
#include <Renderer/ReadbackHandle.h>
#include <vector>

namespace YAPT
{
	class PresentPipeline;

	//render thread side of the pipeline queue: runs the pipelines queued for the frame in order, then presents the output
	class RenderPipelineManager
	{
	public:
		static constexpr uint32_t MAX_PIPELINES_PER_FRAME = 16;

		struct FrameEntry
		{
			RenderPipeline* pipeline;
			int32_t order;
		};

		RenderPipelineManager();

		void initialize(const RenderPipeline::InitializeContext& cntx);
		//expects the device to be idle, shuts down every pipeline it initialized
		void shutdown();

		//only while the render thread is idle, the entries stay referenced by the caller until the next call
		void setFrame(const FrameEntry* entries, size_t count, RenderPipeline* output);
		//takes over one reference, the pipeline is shut down once the GPU can no longer be using it
		void retirePipeline(RenderPipeline* pipeline, uint64_t frameIndex);
		void setSwapChain(SwapChainHandle swapChain);

		JobHandle prepare(const RenderPipeline::PrepareContext& cntx);
		JobHandle update(const RenderPipeline::UpdateContext& cntx);
		//leadingCommandBuffers are submitted before the pipelines' (e.g. the scene's acceleration structure updates)
		void execute(const RenderPipeline::ExecuteContext& cntx, const CommandBufferHandle* leadingCommandBuffers, size_t leadingCommandBufferCount);

		void readbackRequested(ReadbackTarget target);
		TextureHandle getReadbackTextureResource(ReadbackTarget target);
		BufferHandle getReadbackBufferResource(ReadbackTarget target);

	private:

		static constexpr uint32_t MAX_COMMAND_BUFFERS_PER_PIPELINE = 32;

		struct FramePipeline
		{
			RenderPipeline* pipeline;
			RenderPipeline::ExecuteOutput output;
			CommandBufferHandle commandBufferStorage[MAX_COMMAND_BUFFERS_PER_PIPELINE];
		};

		struct RetiredPipeline
		{
			RenderPipeline* pipeline;
			uint64_t retiredOnFrame;
		};

		void ensureInitialized(RenderPipeline* pipeline);
		bool isInitialized(RenderPipeline* pipeline) const;
		void shutdownPipeline(RenderPipeline* pipeline);
		void processRetiredPipelines(bool force);

		JobHandle combineCollectedJobHandles(JobScheduler* jobSystem);

		FramePipeline m_frame[MAX_PIPELINES_PER_FRAME + 1];
		size_t m_frameCount;
		RenderPipeline* m_output;

		std::vector<RenderPipeline*> m_initializedPipelines;
		std::vector<RetiredPipeline> m_retiredPipelines;
		std::vector<JobHandle> m_jobHandles;

		PresentPipeline* m_presentPipeline;
		SwapChainHandle m_swapChain;
		CRenderer* m_renderer;
		static constexpr uint32_t MAX_LEADING_COMMAND_BUFFERS = 4;
		CommandBufferHandle m_frameCommandBuffers[MAX_LEADING_COMMAND_BUFFERS + MAX_COMMAND_BUFFERS_PER_PIPELINE * (MAX_PIPELINES_PER_FRAME + 1)];
	};
}
