#pragma once

#include <Renderer/Shared/RenderPipeline/RenderPipeline.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/ReadbackHandle.h>
#include <vector>

namespace YAPT
{
	class PresentPipeline;
	class RenderPipelineManager
	{
	public:
		RenderPipelineManager();

		void initialize(const RenderPipeline::InitializeContext& cntx);
		void shutdown();
		JobHandle prepare(const RenderPipeline::PrepareContext& cntx);
		JobHandle update(const RenderPipeline::UpdateContext& cntx);
		void execute(const RenderPipeline::ExecuteContext& cntx);

		void readbackRequested(ReadbackTarget target);
		TextureHandle getReadbackTextureResource(ReadbackTarget target);
		BufferHandle getReadbackBufferResource(ReadbackTarget target);

	private:

		static constexpr uint32_t MAX_COMMAND_BUFFERS_PER_PIPELINE = 32;
		static constexpr uint32_t MAX_PIPELINES_PER_FRAME = 16;

		struct ActivePipeline
		{
			RenderPipeline* pipeline;
			int32_t priority;
			RenderPipeline::ExecuteOutput output;
			CommandBufferHandle commandBufferStorage[MAX_COMMAND_BUFFERS_PER_PIPELINE];
		};

		void activatePipeline(RenderPipeline* p, int32_t priority);
		void deactivatePipeline(RenderPipeline* p);

		void checkPipelineChange();

		JobHandle combineCollectedJobHandles(JobScheduler* jobSystem);

		std::vector<RenderPipeline*> m_pipelines;
		std::vector<ActivePipeline> m_activePipelines;
		std::vector<JobHandle> m_jobHandles;
		RenderPipeline* m_mainPipeline;
		PresentPipeline* m_presentPipeline;
		ActivePipeline m_present;
		bool m_presentThisFrame;
		CommandBufferHandle m_frameCommandBuffers[MAX_COMMAND_BUFFERS_PER_PIPELINE * MAX_PIPELINES_PER_FRAME];
		CRenderer* m_renderer;
		int32_t m_lastSelectedRenderPipelineIndex;
		OptionsVarHandle m_activePipelineVar;
	};

}
