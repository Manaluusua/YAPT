#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <algorithm>
#include <vector>

namespace YAPT
{
	struct RenderPipelineBase::Impl
	{
		struct NamedTextureMapping
		{
			NamedRenderPipelineTexture namedTexture;
			size_t nodeIndex;
			size_t slotIndex;
		};

		struct NamedBufferMapping
		{
			NamedRenderPipelineBuffer namedBuffer;
			size_t nodeIndex;
			size_t slotIndex;
		};

		std::vector<RenderStage*> stages;
		std::vector<JobHandle> jobsToWait;
		std::vector<NamedTextureMapping> namedTextureMappings;
		std::vector<NamedBufferMapping> namedBufferMappings;
	};

	RenderPipelineBase::RenderPipelineBase()
		:m_gfxHandle(YAPT_NULL_HANDLE),
		m_graph(nullptr),
		m_renderer(nullptr),
		m_renderResolutionWidth(0),
		m_renderResolutionHeight(0),
		m_renderResolutionDependantResources(nullptr),
		m_renderGraphLifetimeResources(nullptr),
		m_pipelineLifetimeResources(nullptr),
		m_numberOfCommandBuffers(1),
		m_firstPrepareAfterInit(false),
		m_resolutionDependantResourcesNeedRebind(false),
		m_impl(new Impl)
	{

	}
	RenderPipelineBase::~RenderPipelineBase()
	{
		delete m_impl;
	}


	void RenderPipelineBase::initialize(const InitializeContext& cntx)
	{
		m_renderer = cntx.renderer;
		m_gfxHandle = m_renderer->getGfxHandle();
		m_graph = Gfx::createRenderGraph(m_renderer->getGfxHandle());
		m_renderResolutionDependantResources = new RenderResourcesPool(m_renderer->getGfxHandle());
		m_renderGraphLifetimeResources = new RenderResourcesPool(m_renderer->getGfxHandle());
		m_pipelineLifetimeResources = new RenderResourcesPool(m_renderer->getGfxHandle());

		createStages();
		compileRenderGraph();

		m_firstPrepareAfterInit = true;
	}

	void RenderPipelineBase::shutdown()
	{
		for (size_t i = 0; i < m_impl->stages.size(); ++i)
		{
			m_impl->stages[i]->shutdown();
			delete m_impl->stages[i];
		}
		m_impl->stages.clear();

		RenderResourcesPool** pools[] = { &m_renderResolutionDependantResources, &m_renderGraphLifetimeResources, &m_pipelineLifetimeResources };
		for (RenderResourcesPool** pool : pools)
		{
			(*pool)->deallocate();
			delete *pool;
			*pool = nullptr;
		}

		m_impl->namedTextureMappings.clear();
		m_impl->namedBufferMappings.clear();

		Gfx::destroyRenderGraph(m_gfxHandle, m_graph);
		m_graph = nullptr;
	}

	bool RenderPipelineBase::anyStageNeedsRecompile()
	{
		bool needsRecompile = false;
		for (size_t i = 0; i < m_impl->stages.size(); ++i)
		{
			needsRecompile = m_impl->stages[i]->needsRecompile() || needsRecompile;
		}
		return needsRecompile;
	}

	void RenderPipelineBase::compileRenderGraph()
	{
		m_graph->reset();

		for (size_t i = 0; i < m_impl->stages.size(); ++i)
		{
			m_impl->stages[i]->createNodes();
		}
		connectStages();

		m_graph->compile();
		m_graph->setupScheduling(m_numberOfCommandBuffers);

		m_impl->namedTextureMappings.clear();
		m_impl->namedBufferMappings.clear();
		afterRenderGraphCompiled();

		RenderStage::RenderGraphLifetimeData data;
		data.renderGraphLifetimeResources = m_renderGraphLifetimeResources;

		m_renderGraphLifetimeResources->beginGeneration();
		for (size_t i = 0; i < m_impl->stages.size(); ++i)
		{
			m_impl->stages[i]->onRenderGraphCompiled(data);
		}
		m_renderGraphLifetimeResources->endGeneration();

		m_resolutionDependantResourcesNeedRebind = true;
	}

	JobHandle RenderPipelineBase::prepare(const PrepareContext& cntx)
	{
		if (!m_firstPrepareAfterInit && anyStageNeedsRecompile())
		{
			compileRenderGraph();
		}

		size_t renderResWidth = cntx.renderWidth;
		size_t renderResHeight = cntx.renderHeight;

		bool resolutionChanged = renderResWidth != m_renderResolutionWidth || renderResHeight != m_renderResolutionHeight || m_firstPrepareAfterInit;
		if (resolutionChanged || m_resolutionDependantResourcesNeedRebind)
		{
			m_renderResolutionWidth = renderResWidth;
			m_renderResolutionHeight = renderResHeight;
			RenderStage::RenderResolutionDependantResourcesData resolutionChangedData;
			resolutionChangedData.newRenderResolutionWidth = (uint32_t)m_renderResolutionWidth;
			resolutionChangedData.newRenderResolutionHeight = (uint32_t)m_renderResolutionHeight;
			resolutionChangedData.resolutionDependantResourcesPool = m_renderResolutionDependantResources;
			resolutionChangedData.resolutionChanged = resolutionChanged;

			m_renderResolutionDependantResources->beginGeneration();
			for (size_t i = 0; i < m_impl->stages.size(); ++i)
			{
				m_impl->stages[i]->onRenderResolutionChanged(resolutionChangedData);
			}
			m_renderResolutionDependantResources->endGeneration();

			m_resolutionDependantResourcesNeedRebind = false;
		}
		m_impl->jobsToWait.clear();
		m_impl->jobsToWait.reserve(m_impl->stages.size());
		RenderStage::PrepareData stagePrepareContext;
		stagePrepareContext.swapChain = cntx.swapChain;
		stagePrepareContext.prepareTasksPool = cntx.prepareTasksPool;
		for (size_t i = 0; i < m_impl->stages.size(); ++i)
		{
			JobHandle h = m_impl->stages[i]->prepare(stagePrepareContext);
			if (h.isValid())
			{
				m_impl->jobsToWait.push_back(h);
			}
		}

		m_firstPrepareAfterInit = false;
		if (m_impl->jobsToWait.size() > 0)
		{
			return cntx.prepareTasksPool->combineDependencies(m_impl->jobsToWait.data(), m_impl->jobsToWait.size());
		}
		else
		{
			return {};
		}
	}

	JobHandle RenderPipelineBase::update(const UpdateContext& cntx)
	{
		RenderStage::UpdateData stageUpdateContext;
		stageUpdateContext.updateTasksPool = cntx.updateTasksPool;

		m_impl->jobsToWait.clear();
		m_impl->jobsToWait.reserve(m_impl->stages.size());

		//execute nodes (TODO: multithreaded)
		for (size_t i = 0; i < m_impl->stages.size(); ++i)
		{
			JobHandle h = m_impl->stages[i]->update(stageUpdateContext);
			if (h.isValid())
			{
				m_impl->jobsToWait.push_back(h);
			}
		}

		m_firstPrepareAfterInit = false;
		if (m_impl->jobsToWait.size() > 0)
		{
			return cntx.updateTasksPool->combineDependencies(m_impl->jobsToWait.data(), m_impl->jobsToWait.size());
		}
		else
		{
			return {};
		}
	}
	void RenderPipelineBase::prepareExecute(const ExecuteContext& cntx)
	{
		m_graph->prepareExecution(cntx.executeTasksPool);
	}

	void RenderPipelineBase::execute(const ExecuteContext& cntx, ExecuteOutput& output)
	{
		RenderStage::ExecuteData stageExecuteData;
		stageExecuteData.commandBuffersOut = &output.commandBuffers;
		for (size_t i = 0; i < m_impl->stages.size(); ++i)
		{
			m_impl->stages[i]->beforeExecute(stageExecuteData);
		}

		const CommandBufferHandle* buffers = nullptr;
		size_t bufferCount = 0;
		m_graph->recordCommandBuffers(buffers, bufferCount);
		output.commandBuffers.append(buffers, bufferCount);
	}

	void RenderPipelineBase::afterSubmit()
	{
		m_graph->afterSubmit();
	}

	void RenderPipelineBase::addRenderStage(RenderStage* stage)
	{
		RenderStage::InitializeData data;
		data.pipelineLifetimeResources = m_pipelineLifetimeResources;

		stage->setup(m_renderer, m_graph);
		stage->initialize(data);
		m_impl->stages.push_back(stage);
	}

	void RenderPipelineBase::setNamedResourceMapping(NamedRenderPipelineTexture tex, size_t nodeIndex, size_t slotIndex)
	{
		m_impl->namedTextureMappings.push_back({ tex, nodeIndex, slotIndex });
	}
	void RenderPipelineBase::setNamedResourceMapping(NamedRenderPipelineBuffer buff, size_t nodeIndex, size_t slotIndex)
	{
		m_impl->namedBufferMappings.push_back({ buff, nodeIndex, slotIndex });
	}

	TextureHandle RenderPipelineBase::getNamedResource(NamedRenderPipelineTexture tex)
	{
		for (size_t i = 0; i < m_impl->namedTextureMappings.size(); ++i)
		{
			const Impl::NamedTextureMapping& mapping = m_impl->namedTextureMappings[i];
			if (mapping.namedTexture == tex)
			{
				RenderGraphResourceId resId = getRenderGraph()->getRenderGraphResourceIdUsedInSlot(mapping.nodeIndex, mapping.slotIndex);
				return getRenderGraph()->getTextureForResourceId(resId);
			}
		}

		return YAPT_NULL_HANDLE;
	}
	BufferHandle RenderPipelineBase::getNamedResource(NamedRenderPipelineBuffer buff)
	{
		for (size_t i = 0; i < m_impl->namedBufferMappings.size(); ++i)
		{
			const Impl::NamedBufferMapping& mapping = m_impl->namedBufferMappings[i];
			if (mapping.namedBuffer == buff)
			{
				RenderGraphResourceId resId = getRenderGraph()->getRenderGraphResourceIdUsedInSlot(mapping.nodeIndex, mapping.slotIndex);
				return getRenderGraph()->getBufferForResourceId(resId);
			}
		}

		return YAPT_NULL_HANDLE;
	}
}