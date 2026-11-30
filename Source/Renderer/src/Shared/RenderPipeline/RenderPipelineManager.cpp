#include <Renderer/Shared/RenderPipeline/RenderPipelineManager.h>
#include <Renderer/Shared/RenderPipeline/PathTracer/PathTracerPipeline.h>
#include <Renderer/Shared/RenderPipeline/DebugDrawPipeline.h>
#include <Renderer/Shared/RenderPipeline/Realtime/RealtimePipeline.h>
#include <Renderer/Shared/RenderPipeline/PresentPipeline.h>
#include <Renderer/Shared/CRenderer.h>
#include <algorithm>
#include <stdint.h>
#include <Common/Logger.h>

namespace YAPT
{
	RenderPipelineManager::RenderPipelineManager()
		:m_frame{},
		m_frameCount(0),
		m_output(nullptr),
		m_presentPipeline(nullptr),
		m_swapChain(YAPT_NULL_HANDLE),
		m_renderer(nullptr)
	{

	}

	void RenderPipelineManager::initialize(const RenderPipeline::InitializeContext& cntx)
	{
		m_renderer = cntx.renderer;

		m_presentPipeline = new PresentPipeline();
		m_presentPipeline->initialize(cntx);
	}

	void RenderPipelineManager::shutdown()
	{
		m_frameCount = 0;
		m_output = nullptr;

		processRetiredPipelines(true);

		//still referenced from outside the renderer, they are deleted when the last reference goes away
		for (RenderPipeline* pipeline : m_initializedPipelines)
		{
			pipeline->shutdown();
		}
		m_initializedPipelines.clear();

		if (m_presentPipeline)
		{
			m_presentPipeline->shutdown();
			m_presentPipeline->Release();
			m_presentPipeline = nullptr;
		}
	}

	void RenderPipelineManager::setFrame(const FrameEntry* entries, size_t count, RenderPipeline* output)
	{
		if (count > MAX_PIPELINES_PER_FRAME)
		{
			YAPT_LOG_ERROR("%zu render pipelines queued, only %u are run", count, MAX_PIPELINES_PER_FRAME);
			count = MAX_PIPELINES_PER_FRAME;
		}

		FrameEntry sorted[MAX_PIPELINES_PER_FRAME];
		std::copy(entries, entries + count, sorted);
		std::stable_sort(sorted, sorted + count, [](const FrameEntry& a, const FrameEntry& b) { return a.order < b.order; });

		for (size_t i = 0; i < count; ++i)
		{
			m_frame[i].pipeline = sorted[i].pipeline;
		}
		m_frameCount = count;
		m_output = output;
	}

	void RenderPipelineManager::retirePipeline(RenderPipeline* pipeline, uint64_t frameIndex)
	{
		m_retiredPipelines.push_back({ pipeline, frameIndex });
	}

	void RenderPipelineManager::setSwapChain(SwapChainHandle swapChain)
	{
		m_swapChain = swapChain;
	}

	bool RenderPipelineManager::isInitialized(RenderPipeline* pipeline) const
	{
		return std::find(m_initializedPipelines.begin(), m_initializedPipelines.end(), pipeline) != m_initializedPipelines.end();
	}

	void RenderPipelineManager::ensureInitialized(RenderPipeline* pipeline)
	{
		if (isInitialized(pipeline)) return;

		RenderPipeline::InitializeContext cntx;
		cntx.renderer = m_renderer;
		pipeline->initialize(cntx);
		m_initializedPipelines.push_back(pipeline);
	}

	void RenderPipelineManager::shutdownPipeline(RenderPipeline* pipeline)
	{
		auto iter = std::find(m_initializedPipelines.begin(), m_initializedPipelines.end(), pipeline);
		if (iter == m_initializedPipelines.end()) return;

		pipeline->shutdown();
		m_initializedPipelines.erase(iter);
	}

	void RenderPipelineManager::processRetiredPipelines(bool force)
	{
		//some Gfx destroys are immediate, so a pipeline is only shut down once the frames it was recorded into are done
		uint64_t frameIndex = m_renderer->getFrameIndex();
		uint64_t framesInFlight = (uint64_t)m_renderer->getPipelineLength();

		size_t kept = 0;
		for (size_t i = 0; i < m_retiredPipelines.size(); ++i)
		{
			RetiredPipeline& retired = m_retiredPipelines[i];
			bool neverRendered = !isInitialized(retired.pipeline);
			if (force || neverRendered || frameIndex - retired.retiredOnFrame > framesInFlight)
			{
				shutdownPipeline(retired.pipeline);
				retired.pipeline->Release();
			}
			else
			{
				m_retiredPipelines[kept++] = retired;
			}
		}
		m_retiredPipelines.resize(kept);
	}

	JobHandle RenderPipelineManager::prepare(const RenderPipeline::PrepareContext& cntx)
	{
		processRetiredPipelines(false);

		m_jobHandles.clear();
		for (size_t i = 0; i < m_frameCount; ++i)
		{
			ensureInitialized(m_frame[i].pipeline);
			JobHandle h = m_frame[i].pipeline->prepare(cntx);
			if (h.isValid())
			{
				m_jobHandles.push_back(h);
			}
		}

		//after the output pipeline's prepare, a resize reallocates FinalColor there
		TextureHandle finalColor = m_output ? m_output->getNamedResource(RenderPipeline::NamedRenderPipelineTexture::FinalColor) : YAPT_NULL_HANDLE;
		m_presentPipeline->setSource(finalColor);
		m_presentPipeline->setSwapChain(m_swapChain);
		if (m_swapChain != YAPT_NULL_HANDLE)
		{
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
		for (size_t i = 0; i < m_frameCount; ++i)
		{
			JobHandle h = m_frame[i].pipeline->update(cntx);
			if (h.isValid())
			{
				m_jobHandles.push_back(h);
			}
		}
		if (m_swapChain != YAPT_NULL_HANDLE)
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
		size_t frameCount = m_frameCount;
		if (m_swapChain != YAPT_NULL_HANDLE)
		{
			m_frame[frameCount++].pipeline = m_presentPipeline;
		}
		if (frameCount == 0) return;

		//serially and in order: preparing a graph's execution records the resource states the next graph starts from
		for (size_t i = 0; i < frameCount; ++i)
		{
			m_frame[i].output.commandBuffers = { m_frame[i].commandBufferStorage, 0, MAX_COMMAND_BUFFERS_PER_PIPELINE };
			m_frame[i].pipeline->prepareExecute(cntx);
		}

		//recording is independent per pipeline, the submission below keeps the frame order
		struct ExecuteJob
		{
			RenderPipeline* pipeline;
			const RenderPipeline::ExecuteContext* cntx;
			RenderPipeline::ExecuteOutput* output;
		};
		ExecuteJob jobs[MAX_PIPELINES_PER_FRAME + 1];
		m_jobHandles.clear();
		for (size_t i = 1; i < frameCount; ++i)
		{
			jobs[i] = { m_frame[i].pipeline, &cntx, &m_frame[i].output };
			m_jobHandles.push_back(cntx.executeTasksPool->submit([](void* usrData)
				{
					ExecuteJob* job = static_cast<ExecuteJob*>(usrData);
					job->pipeline->execute(*job->cntx, *job->output);
				}, &jobs[i]));
		}
		m_frame[0].pipeline->execute(cntx, m_frame[0].output);
		cntx.executeTasksPool->wait(combineCollectedJobHandles(cntx.executeTasksPool));

		uint32_t commandBufferCount = 0;
		for (size_t i = 0; i < frameCount; ++i)
		{
			const CommandBufferList& list = m_frame[i].output.commandBuffers;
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
			m_frame[i].pipeline->afterSubmit();
		}
	}

	void RenderPipelineManager::readbackRequested(ReadbackTarget target)
	{
		//TODO
	}
	TextureHandle RenderPipelineManager::getReadbackTextureResource(ReadbackTarget target)
	{
		if (m_output)
		{
			return m_output->getNamedResource(RenderPipeline::NamedRenderPipelineTexture::FinalColor);
		}
		return YAPT_NULL_HANDLE;
	}
	BufferHandle RenderPipelineManager::getReadbackBufferResource(ReadbackTarget target)
	{
		//TODO
		return YAPT_NULL_HANDLE;
	}

	JobHandle RenderPipelineManager::combineCollectedJobHandles(JobScheduler* jobSystem)
	{
		if (m_jobHandles.empty()) return {};
		if (m_jobHandles.size() == 1) return m_jobHandles[0];
		return jobSystem->combineDependencies(m_jobHandles.data(), m_jobHandles.size());
	}

	namespace
	{
		RenderPipeline* createPathTracerPipeline(void* userData)
		{
			return new PathTracerPipeline((PathTraceStage::PathIntegratorType)(uintptr_t)userData);
		}
		RenderPipeline* createDebugDrawPipeline(void*)
		{
			return new DebugDrawPipeline();
		}
		RenderPipeline* createRealtimePipeline(void*)
		{
			return new RealtimePipeline();
		}
	}

	void registerBuiltinPipelines(CRenderer& renderer)
	{
		renderer.registerRenderPipelineType("BPT", createPathTracerPipeline, (void*)(uintptr_t)PathTraceStage::PathIntegratorType::BACKWARDS);
		renderer.registerRenderPipelineType("BPT_WITH_NEE", createPathTracerPipeline, (void*)(uintptr_t)PathTraceStage::PathIntegratorType::BACKWARDS_WITH_NEE);
		renderer.registerRenderPipelineType("BDPT", createPathTracerPipeline, (void*)(uintptr_t)PathTraceStage::PathIntegratorType::BIDIRECTIONAL);
		//the debug views don't have their modes wired up yet, all three draw the same
		renderer.registerRenderPipelineType("DBG_Normals", createDebugDrawPipeline, nullptr);
		renderer.registerRenderPipelineType("DBG_Tangents", createDebugDrawPipeline, nullptr);
		renderer.registerRenderPipelineType("DBG_UV", createDebugDrawPipeline, nullptr);
		renderer.registerRenderPipelineType("Realtime (WIP)", createRealtimePipeline, nullptr);
	}
}
