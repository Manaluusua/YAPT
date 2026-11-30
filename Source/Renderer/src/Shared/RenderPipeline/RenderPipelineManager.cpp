#include <Renderer/Shared/RenderPipeline/RenderPipelineManager.h>
#include <Renderer/Shared/RenderPipeline/PathTracer/PathTracerPipeline.h>
#include <Renderer/Shared/RenderPipeline/DebugDrawPipeline.h>
#include <Renderer/Shared/RenderPipeline/Realtime/RealtimePipeline.h>
#include <Renderer/Shared/RenderPipeline/PresentPipeline.h>
#include <Renderer/Shared/CRenderer.h>
#include <algorithm>
namespace YAPT
{
	const size_t PIPELINE_INDEX_PT = 0;
	const size_t PIPELINE_INDEX_BDPT = 1;
	const size_t PIPELINE_INDEX_DEBUG = 2;
	const size_t PIPELINE_INDEX_REALTIME = 4;

	const int32_t MAIN_PIPELINE_PRIORITY = 0;

	RenderPipelineManager::RenderPipelineManager()
		:m_mainPipeline(nullptr),
		m_presentPipeline(nullptr),
		m_present{},
		m_presentThisFrame(false),
		m_renderer(nullptr),
		m_lastSelectedRenderPipelineIndex(-1)
	{

	}

	void RenderPipelineManager::initialize(const RenderPipeline::InitializeContext& cntx)
	{
		m_activePipelineVar = cntx.renderer->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_ACTIVE_RENDERPIPELINE);
		m_pipelines.push_back(new PathTracerPipeline(PathTraceStage::PathIntegratorType::BACKWARDS));
		m_pipelines.push_back(new PathTracerPipeline(PathTraceStage::PathIntegratorType::BACKWARDS_WITH_NEE));
		m_pipelines.push_back(new PathTracerPipeline(PathTraceStage::PathIntegratorType::BIDIRECTIONAL));
		m_pipelines.push_back(new DebugDrawPipeline());
		m_pipelines.push_back(new RealtimePipeline());

		m_renderer = cntx.renderer;
		m_lastSelectedRenderPipelineIndex = -1;

		m_presentPipeline = new PresentPipeline();
		m_presentPipeline->initialize(cntx);
		m_present.pipeline = m_presentPipeline;

		checkPipelineChange();

	}
	void RenderPipelineManager::shutdown()
	{
		while (!m_activePipelines.empty())
		{
			deactivatePipeline(m_activePipelines.back().pipeline);
		}
		m_mainPipeline = nullptr;

		for (auto pipeline : m_pipelines)
		{
			delete pipeline;
		}
		m_pipelines.clear();

		if (m_presentPipeline)
		{
			m_presentPipeline->shutdown();
			delete m_presentPipeline;
			m_presentPipeline = nullptr;
			m_present.pipeline = nullptr;
		}

		m_pipelines.clear();
	}

	void RenderPipelineManager::checkPipelineChange()
	{
		//TODO: do this properly
		int32_t currentPipeline = (int32_t)m_activePipelineVar.get();

		if (currentPipeline == m_lastSelectedRenderPipelineIndex) return;

		const char* pipelineToActivate = m_activePipelineVar.options[currentPipeline];

		size_t pipelineIndex = -1;

		if(std::strcmp(pipelineToActivate, "BPT") == 0)
		{
			pipelineIndex = 0;
		}
		else if (std::strcmp(pipelineToActivate, "BPT_WITH_NEE") == 0)
		{
			pipelineIndex = 1;
		}
		else if (std::strcmp(pipelineToActivate, "BDPT") == 0)
		{
			pipelineIndex = 2;
		}
		else if (std::strcmp(pipelineToActivate, "DBG_Normals") == 0)
		{
			pipelineIndex = 3;
		}
		else if (std::strcmp(pipelineToActivate, "DBG_Tangents") == 0)
		{
			pipelineIndex = 3;
		}
		else if (std::strcmp(pipelineToActivate, "DBG_UV") == 0)
		{
			pipelineIndex = 3;
		}
		else if (std::strcmp(pipelineToActivate, "Realtime (WIP)") == 0)
		{
			pipelineIndex = PIPELINE_INDEX_REALTIME;
		}

		if (pipelineIndex == size_t(-1)) return;

		if (m_pipelines[pipelineIndex] == m_mainPipeline)
		{

			if (pipelineIndex == PIPELINE_INDEX_DEBUG)
			{
				//TODO: setup debug pipeline
			}

		}
		else
		{
			if (m_mainPipeline != nullptr)
			{
				Gfx::waitForDeviceIdle(m_renderer->getGfxHandle());
				deactivatePipeline(m_mainPipeline);
			}
			m_mainPipeline = m_pipelines[pipelineIndex];
			activatePipeline(m_mainPipeline, MAIN_PIPELINE_PRIORITY);
		}

		

		m_lastSelectedRenderPipelineIndex = currentPipeline;
	}

	JobHandle RenderPipelineManager::prepare(const RenderPipeline::PrepareContext& cntx)
	{
		checkPipelineChange();
		m_jobHandles.clear();
		for (ActivePipeline& active : m_activePipelines)
		{
			JobHandle h = active.pipeline->prepare(cntx);
			if (h.isValid())
			{
				m_jobHandles.push_back(h);
			}
		}

		//after the output pipeline's prepare, a resize reallocates FinalColor there
		TextureHandle finalColor = m_mainPipeline ? m_mainPipeline->getNamedResource(RenderPipeline::NamedRenderPipelineTexture::FinalColor) : YAPT_NULL_HANDLE;
		m_presentThisFrame = finalColor != YAPT_NULL_HANDLE;
		if (m_presentThisFrame)
		{
			m_presentPipeline->setSource(finalColor);
			JobHandle h = m_presentPipeline->prepare(cntx);
			if (h.isValid())
			{
				m_jobHandles.push_back(h);
			}
		}
		return combineCollectedJobHandles(cntx.prepareTasksPool);
	}

	JobHandle RenderPipelineManager::update(const RenderPipeline::UpdateContext& cntx)
	{
		m_jobHandles.clear();
		for (ActivePipeline& active : m_activePipelines)
		{
			JobHandle h = active.pipeline->update(cntx);
			if (h.isValid())
			{
				m_jobHandles.push_back(h);
			}
		}
		if (m_presentThisFrame)
		{
			JobHandle h = m_presentPipeline->update(cntx);
			if (h.isValid())
			{
				m_jobHandles.push_back(h);
			}
		}
		return combineCollectedJobHandles(cntx.updateTasksPool);
	}

	void RenderPipelineManager::execute(const RenderPipeline::ExecuteContext& cntx)
	{
		ActivePipeline* frame[MAX_PIPELINES_PER_FRAME];
		size_t frameCount = 0;
		for (ActivePipeline& active : m_activePipelines)
		{
			if (frameCount < MAX_PIPELINES_PER_FRAME - 1)
			{
				frame[frameCount++] = &active;
			}
		}
		if (m_presentThisFrame)
		{
			frame[frameCount++] = &m_present;
		}
		if (frameCount == 0) return;

		//serially and in order: preparing a graph's execution records the resource states the next graph starts from
		for (size_t i = 0; i < frameCount; ++i)
		{
			frame[i]->output.commandBuffers = { frame[i]->commandBufferStorage, 0, MAX_COMMAND_BUFFERS_PER_PIPELINE };
			frame[i]->pipeline->prepareExecute(cntx);
		}

		for (size_t i = 0; i < frameCount; ++i)
		{
			frame[i]->pipeline->execute(cntx, frame[i]->output);
		}

		uint32_t commandBufferCount = 0;
		for (size_t i = 0; i < frameCount; ++i)
		{
			const CommandBufferList& list = frame[i]->output.commandBuffers;
			for (uint32_t k = 0; k < list.count; ++k)
			{
				m_frameCommandBuffers[commandBufferCount++] = list.data[k];
			}
		}
		if (commandBufferCount > 0)
		{
			Gfx::submitCommandBuffers(m_renderer->getGfxHandle(), m_frameCommandBuffers, commandBufferCount);
		}

		for (size_t i = 0; i < frameCount; ++i)
		{
			frame[i]->pipeline->afterSubmit();
		}
	}

	void RenderPipelineManager::readbackRequested(ReadbackTarget target)
	{
		//TODO
	}
	TextureHandle RenderPipelineManager::getReadbackTextureResource(ReadbackTarget target)
	{
		if (m_mainPipeline)
		{
			return m_mainPipeline->getNamedResource(RenderPipeline::NamedRenderPipelineTexture::FinalColor);
		}
		return YAPT_NULL_HANDLE;
	}
	BufferHandle RenderPipelineManager::getReadbackBufferResource(ReadbackTarget target)
	{
		//TODO
		return YAPT_NULL_HANDLE;
	}

	void RenderPipelineManager::activatePipeline(RenderPipeline* p, int32_t priority)
	{

		RenderPipeline::InitializeContext cntx;
		cntx.renderer = m_renderer;
		p->initialize(cntx);

		ActivePipeline active;
		active.pipeline = p;
		active.priority = priority;

		auto insertPos = std::upper_bound(m_activePipelines.begin(), m_activePipelines.end(), priority,
			[](int32_t prio, const ActivePipeline& a) { return prio < a.priority; });
		m_activePipelines.insert(insertPos, std::move(active));
	}
	void RenderPipelineManager::deactivatePipeline(RenderPipeline* p)
	{
		if (!p) return;

		auto iter = std::find_if(m_activePipelines.begin(), m_activePipelines.end(),
			[p](const ActivePipeline& a) { return a.pipeline == p; });
		if (iter == m_activePipelines.end()) return;

		p->shutdown();
		m_activePipelines.erase(iter);
	}

	JobHandle RenderPipelineManager::combineCollectedJobHandles(JobScheduler* jobSystem)
	{
		if (m_jobHandles.empty()) return {};
		if (m_jobHandles.size() == 1) return m_jobHandles[0];
		return jobSystem->combineDependencies(m_jobHandles.data(), m_jobHandles.size());
	}
}
