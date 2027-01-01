#include <RealtimeRenderer/WorldCacheStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Common/Logger.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	namespace
	{
		//every node has the buffers of the cache in the first slots
		enum CountSlots { COUNT_SLOT_REQUEST_ARGUMENTS = WorldCacheStage::CACHE_BUFFER_COUNT };
		enum RequestSlots { REQUEST_SLOT_REQUEST_ARGUMENTS = WorldCacheStage::CACHE_BUFFER_COUNT };
		enum GrantSlots { GRANT_SLOT_REQUEST_ARGUMENTS = WorldCacheStage::CACHE_BUFFER_COUNT, GRANT_SLOT_GRANTED_REQUESTS, GRANT_SLOT_UPDATE_ARGUMENTS };
		enum UpdateSlots { UPDATE_SLOT_GRANTED_REQUESTS = WorldCacheStage::CACHE_BUFFER_COUNT, UPDATE_SLOT_UPDATE_ARGUMENTS, UPDATE_SLOT_ENVIRONMENT };

		const size_t LIST_SIZE_IN_BYTES = size_t(GI_CACHE_CELL_COUNT) * sizeof(uint32_t);
		const size_t BUFFER_SIZES[] =
		{
			LIST_SIZE_IN_BYTES,
			LIST_SIZE_IN_BYTES,
			size_t(GI_CACHE_CELL_COUNT) * GI_CACHE_CELL_SIZE_IN_BYTES,
			size_t(GI_CACHE_STATE_UINTS) * sizeof(uint32_t),
			GI_CACHE_LIST_HEADER_SIZE_IN_BYTES + LIST_SIZE_IN_BYTES
		};
		const char* const BUFFER_NAMES[] = { "GI Cache Keys", "GI Cache Request Frames", "GI Cache Cells", "GI Cache State", "GI Cache Requests" };
		static_assert(countOf(BUFFER_SIZES) == WorldCacheStage::CACHE_BUFFER_COUNT && countOf(BUFFER_NAMES) == WorldCacheStage::CACHE_BUFFER_COUNT, "every buffer needs a size and a name");
		static_assert(GI_CACHE_STATE_UINTS <= GI_CACHE_CELL_COUNT, "the state is cleared together with the cells");
		static_assert(GI_CACHE_CELL_COUNT <= GI_CACHE_LIST_CELL_MASK, "requests have 24 bits for the cell");

		//the state has room for the last GI_CACHE_STATS_FRAMES frames
		const uint64_t STATS_INTERVAL_IN_FRAMES = 30;
		const size_t STATS_OFFSET_IN_BYTES = GI_CACHE_STATE_STATS * sizeof(uint32_t);
		const size_t STATS_SIZE_IN_BYTES = GI_CACHE_STATS_FRAMES * GI_CACHE_STATS_FRAME_UINTS * sizeof(uint32_t);

		const RenderGraphBufferSlotDefinition INDIRECT_ARGUMENTS(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE);

		RenderGraphBufferSlotDefinition storage(AccessFlags access)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, access, SHADERSTAGE_COMPUTE);
		}

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}
	}

	WorldCacheStage::WorldCacheStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_lightData(lightData),
		m_giData(giData),
		m_prepareNode(nullptr),
		m_countNode(nullptr),
		m_requestNode(nullptr),
		m_grantNode(nullptr),
		m_updateNode(nullptr),
		m_freeNode(nullptr),
		m_requestArguments(YAPT_NULL_HANDLE),
		m_grantedRequests(YAPT_NULL_HANDLE),
		m_updateArguments(YAPT_NULL_HANDLE),
		m_hasCells(false),
		m_needsClear(false),
		m_runs(false),
		m_clears(false),
		m_statsReadback(YAPT_NULL_HANDLE),
		m_statsFence(InvalidFenceHandle),
		m_lastStatsFrame(0),
		m_lastLoggedFrame(0)
	{
		for (BufferHandle& buffer : m_buffers)
		{
			buffer = YAPT_NULL_HANDLE;
		}
	}

	WorldCacheStage::~WorldCacheStage()
	{

	}

	RenderGraphBufferSlotDefinition WorldCacheStage::getBufferSlotDefinition()
	{
		return storage(ACCESS_FLAGS_READ_WRITE);
	}

	BufferViewHandle WorldCacheStage::getBufferView(GfxApiHandle gfx, CacheBuffer type, BufferHandle buffer)
	{
		if (type != CACHE_BUFFER_CELLS)
		{
			return getRawView(gfx, buffer);
		}
		BufferViewDesc desc;
		desc.structureStrideInBytes = GI_CACHE_CELL_SIZE_IN_BYTES;
		return Gfx::getBufferView(gfx, buffer, desc);
	}

	void WorldCacheStage::initialize(const InitializeData& data)
	{
		m_logStatsVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_GI_LOG_STATS);

		PrefixSumDesc bucketSumsDesc = {};
		bucketSumsDesc.name = "giCachePriorities";
		bucketSumsDesc.maxCount = GI_CACHE_STATE_BUCKET_SUMS_COUNT;
		bucketSumsDesc.inPlace = true;
		m_bucketSums.initialize(getRenderer(), bucketSumsDesc);
		if (!m_giData->isSupported())
		{
			return;
		}

		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		PostProcessComputePassUtility* passes[] = { &m_clearPass, &m_preparePass, &m_countPass, &m_requestPass, &m_grantPass, &m_freePass };
		const char* const pipelines[] = { "realtimeGICacheClear", "realtimeGICachePrepare", "realtimeGICacheCount", "realtimeGICacheRequest", "realtimeGICacheGrant", "realtimeGICacheFree" };
		for (size_t i = 0; i < (size_t)countOf(passes); ++i)
		{
			passes[i]->init(getRenderer(), shaders->getShaderPipeline(pipelines[i]));
			passes[i]->createPipelineState();
		}

		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		StaticSamplerEntry samplers[] =
		{
			{"g_colorSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_REPEAT)}
		};
		m_updatePass.init(getRenderer(), shaders->getShaderPipeline("realtimeGICacheUpdate"), samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_updatePass.createPipelineState();
	}

	void WorldCacheStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		m_hasCells = m_giData->usesWorldCache();

		const RenderGraphNodeSlotDefinition cache = { getBufferSlotDefinition() };
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache };
			m_prepareNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					WorldCacheStage* stage = static_cast<WorldCacheStage*>(usrData);
					if (stage->m_clears)
					{
						stage->m_clearPass.dispatch(execContext.cmdBuffer, GI_CACHE_CELL_COUNT / GI_CACHE_GROUP_SIZE, 1, 1);
					}
					else if (stage->m_runs)
					{
						stage->m_preparePass.dispatch(execContext.cmdBuffer, 1, 1, 1);
					}
				}, this, "giPrepareCells");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache, storage(ACCESS_FLAGS_WRITE) };
			m_countNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					WorldCacheStage* stage = static_cast<WorldCacheStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_countPass.dispatch(execContext.cmdBuffer, 1, 1, 1);
					}
				}, this, "giCountCells");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache, INDIRECT_ARGUMENTS };
			m_requestNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					WorldCacheStage* stage = static_cast<WorldCacheStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_requestPass.dispatchIndirect(execContext.cmdBuffer, stage->m_requestArguments, 0);
					}
				}, this, "giRequestCells");
		}
		m_bucketSums.createNodes(graph);
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache, INDIRECT_ARGUMENTS, storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE) };
			m_grantNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					WorldCacheStage* stage = static_cast<WorldCacheStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_grantPass.dispatchIndirect(execContext.cmdBuffer, stage->m_requestArguments, 0);
					}
				}, this, "giGrantCells");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache, storage(ACCESS_FLAGS_READ_WRITE), INDIRECT_ARGUMENTS,
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)} };
			m_updateNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					WorldCacheStage* stage = static_cast<WorldCacheStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_updatePass.dispatchIndirect(execContext.cmdBuffer, stage->m_updateArguments, 0);
					}
				}, this, "giUpdateCells");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache };
			m_freeNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					WorldCacheStage* stage = static_cast<WorldCacheStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_freePass.dispatch(execContext.cmdBuffer, GI_CACHE_CELL_COUNT / GI_CACHE_FREE_PASSES / GI_CACHE_GROUP_SIZE, 1, 1);
					}
				}, this, "giFreeCells");
		}

		const RenderStageConnection sumsIn = m_bucketSums.getInput(PrefixSumUtility::CONNECTION_VALUES);
		const RenderStageConnection sumsOut = m_bucketSums.getOutput(PrefixSumUtility::CONNECTION_SUMS);
		for (size_t i = 0; i < CACHE_BUFFER_COUNT; ++i)
		{
			graph->createEdge(m_countNode, i, m_requestNode, i);
			if (i == CACHE_BUFFER_STATE)
			{
				graph->createEdge(m_requestNode, i, sumsIn.node, sumsIn.slot);
				graph->createEdge(sumsOut.node, sumsOut.slot, m_grantNode, i);
			}
			else
			{
				graph->createEdge(m_requestNode, i, m_grantNode, i);
			}
			graph->createEdge(m_grantNode, i, m_updateNode, i);
			//carries over to the next frame, the state is also read back
			graph->markSlotUsedAfterGraph(m_freeNode, i);
		}
		graph->createEdge(m_countNode, COUNT_SLOT_REQUEST_ARGUMENTS, m_requestNode, REQUEST_SLOT_REQUEST_ARGUMENTS);
		graph->createEdge(m_countNode, COUNT_SLOT_REQUEST_ARGUMENTS, m_grantNode, GRANT_SLOT_REQUEST_ARGUMENTS);
		graph->createEdge(m_grantNode, GRANT_SLOT_GRANTED_REQUESTS, m_updateNode, UPDATE_SLOT_GRANTED_REQUESTS);
		graph->createEdge(m_grantNode, GRANT_SLOT_UPDATE_ARGUMENTS, m_updateNode, UPDATE_SLOT_UPDATE_ARGUMENTS);
	}

	bool WorldCacheStage::needsRecompile()
	{
		return m_giData->usesWorldCache() != m_hasCells;
	}

	void WorldCacheStage::destroyBuffers()
	{
		for (BufferHandle& buffer : m_buffers)
		{
			if (buffer != YAPT_NULL_HANDLE)
			{
				Gfx::destroyBuffer(getRenderer()->getGfxHandle(), buffer);
				buffer = YAPT_NULL_HANDLE;
			}
		}
	}

	void WorldCacheStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraph* graph = getGraph();
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		const size_t unusedSize = GI_CACHE_CELL_SIZE_IN_BYTES;

		RenderGraphResourceId stateId = m_prepareNode->getRenderGraphResourceIdForSlot(CACHE_BUFFER_STATE);
		graph->markExtraUsageFlagsForResource(stateId, RESOURCE_USAGE_COPY_SOURCE);

		//The cells survive when the graph is compiled again for another reason. The request frames are only comparable while the cache runs, so
		//it always starts empty when the mode changes
		const bool hadCells = m_buffers[CACHE_BUFFER_KEYS] != YAPT_NULL_HANDLE && Gfx::getDesc(gfx, m_buffers[CACHE_BUFFER_KEYS]).sizeInBytes > unusedSize;
		if (m_buffers[CACHE_BUFFER_KEYS] == YAPT_NULL_HANDLE || hadCells != m_hasCells)
		{
			destroyBuffers();
			for (size_t i = 0; i < CACHE_BUFFER_COUNT; ++i)
			{
				const RenderGraphResourceId id = m_prepareNode->getRenderGraphResourceIdForSlot(i);
				const BufferDesc desc(graph->getRenderGraphResourceDescription(id).resourceUsage | RESOURCE_USAGE_COPY_SOURCE, m_hasCells ? BUFFER_SIZES[i] : unusedSize);
				m_buffers[i] = Gfx::createBuffer(gfx, desc, ResourceStateDescription::defaultInitialResourceState(), BUFFER_NAMES[i]);
			}
			m_needsClear = m_hasCells;
		}
		for (size_t i = 0; i < CACHE_BUFFER_COUNT; ++i)
		{
			graph->setRenderGraphResourceBuffer(m_prepareNode->getRenderGraphResourceIdForSlot(i), m_buffers[i]);
		}

		struct FrameBuffer
		{
			BufferHandle* buffer;
			RenderGraphResourceId id;
			size_t size;
			const char* name;
		};
		const FrameBuffer frameBuffers[] =
		{
			{ &m_requestArguments, m_countNode->getRenderGraphResourceIdForSlot(COUNT_SLOT_REQUEST_ARGUMENTS), sizeof(DispatchIndirectArguments), "GI Cache Request Args" },
			{ &m_grantedRequests, m_grantNode->getRenderGraphResourceIdForSlot(GRANT_SLOT_GRANTED_REQUESTS), m_hasCells ? LIST_SIZE_IN_BYTES : unusedSize, "GI Cache Granted Requests" },
			{ &m_updateArguments, m_grantNode->getRenderGraphResourceIdForSlot(GRANT_SLOT_UPDATE_ARGUMENTS), sizeof(DispatchIndirectArguments), "GI Cache Update Args" }
		};
		for (const FrameBuffer& frameBuffer : frameBuffers)
		{
			*frameBuffer.buffer = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(frameBuffer.id).resourceUsage, frameBuffer.size), frameBuffer.name);
			graph->setRenderGraphResourceBuffer(frameBuffer.id, *frameBuffer.buffer);
		}
		m_bucketSums.onRenderGraphCompiled(data.renderGraphLifetimeResources);
	}

	void WorldCacheStage::shutdown()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_bucketSums.shutdown();
		if (m_giData->isSupported())
		{
			for (PostProcessComputePassUtility* pass : { &m_clearPass, &m_preparePass, &m_countPass, &m_requestPass, &m_grantPass, &m_updatePass, &m_freePass })
			{
				pass->deinit();
			}
		}
		destroyBuffers();
		if (m_statsFence != InvalidFenceHandle)
		{
			Gfx::freeFence(gfx, m_statsFence);
			m_statsFence = InvalidFenceHandle;
		}
		if (m_statsReadback != YAPT_NULL_HANDLE)
		{
			Gfx::destroyBuffer(gfx, m_statsReadback);
			m_statsReadback = YAPT_NULL_HANDLE;
		}
	}

	JobHandle WorldCacheStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle WorldCacheStage::update(const UpdateData& data)
	{
		const uint32_t sumsOffset = GI_CACHE_STATE_BUCKET_SUMS * sizeof(uint32_t);
		m_bucketSums.update(m_hasCells && m_giData->isRunning() ? GI_CACHE_STATE_BUCKET_SUMS_COUNT : 0, sumsOffset, sumsOffset);
		return {};
	}

	void WorldCacheStage::beforeExecute(const ExecuteData& data)
	{
		//only known once the pipelines are recorded
		const TopLevelAccelerationStructureHandle scene = getRenderer()->getSceneGpuData()->getTopLevelAccelerationStructure();
		m_runs = m_hasCells && m_giData->isRunning() && scene != YAPT_NULL_HANDLE;
		m_clears = m_runs && m_needsClear;
		if (m_runs)
		{
			m_needsClear = false;
			updateDescriptors(scene);
		}
	}

	void WorldCacheStage::updateDescriptors(TopLevelAccelerationStructureHandle scene)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BufferViewHandle cache[CACHE_BUFFER_COUNT];
		for (size_t i = 0; i < CACHE_BUFFER_COUNT; ++i)
		{
			cache[i] = getBufferView(gfx, (CacheBuffer)i, m_buffers[i]);
		}
		BufferViewHandle requestArguments = getRawView(gfx, m_requestArguments);
		BufferViewHandle grantedRequests = getRawView(gfx, m_grantedRequests);
		BufferViewHandle updateArguments = getRawView(gfx, m_updateArguments);
		BufferViewHandle giConstants = m_giData->getConstantsView();
		{
			//a pass ignores what its shader doesn't use
			DescriptorSetUpdate updates[] = {
				{71, 0, 1, DescriptorPtr(&giConstants)},
				{86, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_KEYS])},
				{87, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_REQUEST_FRAMES])},
				{88, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_CELLS])},
				{89, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_STATE])},
				{90, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_REQUESTS])},
				{91, 0, 1, DescriptorPtr(&requestArguments)},
				{92, 0, 1, DescriptorPtr(&grantedRequests)},
				{93, 0, 1, DescriptorPtr(&updateArguments)}
			};
			for (PostProcessComputePassUtility* pass : { &m_clearPass, &m_preparePass, &m_countPass, &m_requestPass, &m_grantPass, &m_freePass })
			{
				pass->reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
			}
		}
		{
			BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
			BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
			BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
			BufferViewHandle lights = m_lightData->getLightsView();
			BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
			BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
			BufferViewHandle lightNodes = m_giData->getLightTree().getNodesView();
			BufferViewHandle lightIndices = m_giData->getLightTree().getIndicesView();
			TextureViewHandle environment = getGraph()->getTextureViewFromNodeSlot(m_updateNode->getSortedIndex(), UPDATE_SLOT_ENVIRONMENT);
			BufferViewHandle instanceMotion = m_sceneResources->getInstanceMotion().getInstanceWordsView();
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(&viewConstants)},
				{3, 0, 1, DescriptorPtr(&transforms)},
				{4, 0, 1, DescriptorPtr(&matMeshIndices)},
				{5, 0, 1, DescriptorPtr(&lights)},
				{6, 0, 1, DescriptorPtr(&materialEntries)},
				{7, 0, 1, DescriptorPtr(&meshEntries)},
				{65, 0, 1, DescriptorPtr(&instanceMotion)},
				{71, 0, 1, DescriptorPtr(&giConstants)},
				{78, 0, 1, DescriptorPtr(&scene)},
				{81, 0, 1, DescriptorPtr(&lightNodes)},
				{82, 0, 1, DescriptorPtr(&lightIndices)},
				{83, 0, 1, DescriptorPtr(&environment)},
				{86, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_KEYS])},
				{87, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_REQUEST_FRAMES])},
				{88, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_CELLS])},
				{89, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_STATE])},
				{90, 0, 1, DescriptorPtr(&cache[CACHE_BUFFER_REQUESTS])},
				{92, 0, 1, DescriptorPtr(&grantedRequests)}
			};
			m_updatePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
			m_updatePass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
			m_updatePass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		}
	}

	void WorldCacheStage::afterSubmit()
	{
		updateStats();
	}

	//every STATS_INTERVAL_IN_FRAMES while _DEBUG.GI.LogStats is on
	void WorldCacheStage::updateStats()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		if (m_statsFence != InvalidFenceHandle)
		{
			if (Gfx::getFenceState(gfx, m_statsFence) != FenceState::Signaled)
			{
				return;
			}
			Gfx::freeFence(gfx, m_statsFence);
			m_statsFence = InvalidFenceHandle;
			logStats();
		}

		const uint64_t frame = getRenderer()->getFrameIndex();
		if (m_logStatsVar.get() == 0 || !m_runs || frame - m_lastStatsFrame < STATS_INTERVAL_IN_FRAMES)
		{
			return;
		}
		m_lastStatsFrame = frame;

		if (m_statsReadback == YAPT_NULL_HANDLE)
		{
			m_statsReadback = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, STATS_SIZE_IN_BYTES, MemoryType::CPU_MAPPABLE_READBACK), ResourceStateDescription::defaultInitialResourceState(), "GI Cache Stats Readback");
		}
		BufferReadbackDefinition copy;
		copy.src = m_buffers[CACHE_BUFFER_STATE];
		copy.dst = m_statsReadback;
		copy.def = { STATS_OFFSET_IN_BYTES, 0, STATS_SIZE_IN_BYTES };
		ReadbackDefinitions defs = {};
		defs.bufferReadbackDefinitions = &copy;
		defs.bufferReadbackCount = 1;
		m_statsFence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
		Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_statsFence);
	}

	void WorldCacheStage::logStats()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		uint32_t stats[GI_CACHE_STATS_FRAMES][GI_CACHE_STATS_FRAME_UINTS];
		static_assert(sizeof(stats) == STATS_SIZE_IN_BYTES, "the layout is the one of the buffer");
		memcpy(stats, Gfx::map(gfx, m_statsReadback, 0, STATS_SIZE_IN_BYTES), STATS_SIZE_IN_BYTES);
		Gfx::unmap(gfx, m_statsReadback, 0, 0);

		uint32_t frames = 0;
		uint32_t newestFrame = m_lastLoggedFrame;
		uint32_t cells = 0;
		uint32_t sums[GI_CACHE_STATE_COUNTERS] = {};
		uint32_t maxima[GI_CACHE_STATE_COUNTERS] = {};
		for (const uint32_t* frame : stats)
		{
			if (frame[0] <= m_lastLoggedFrame)
			{
				continue;
			}
			++frames;
			if (frame[0] > newestFrame)
			{
				newestFrame = frame[0];
				cells = frame[1 + GI_CACHE_STATE_USED];
			}
			for (size_t i = 0; i < GI_CACHE_STATE_COUNTERS; ++i)
			{
				sums[i] += frame[1 + i];
				maxima[i] = glm::max(maxima[i], frame[1 + i]);
			}
		}
		m_lastLoggedFrame = newestFrame;
		if (frames == 0)
		{
			return;
		}
		YAPT_LOG_DEBUG("Realtime GI: %u cells, in the last %u frames %u new, %u removed, at most %u requests and %u updates per frame, light up to %u frames old, %u without room, %u duplicates",
			cells, frames, sums[GI_CACHE_STATE_CREATED], sums[GI_CACHE_STATE_FREED], maxima[GI_CACHE_STATE_REQUESTED], maxima[GI_CACHE_STATE_UPDATED], maxima[GI_CACHE_STATE_OLDEST_LIGHT],
			sums[GI_CACHE_STATE_NO_ROOM], sums[GI_CACHE_STATE_DUPLICATES]);
		if (m_giData->usesProbes())
		{
			YAPT_LOG_DEBUG("Realtime GI: in the last %u frames %u new probes, at most %u new ones, %u requests and %u updates per frame", frames, sums[GI_CACHE_STATE_NEW_PROBES],
				maxima[GI_CACHE_STATE_NEW_PROBES], maxima[GI_CACHE_STATE_PROBE_REQUESTS], maxima[GI_CACHE_STATE_UPDATED_PROBES]);
		}
	}

	RenderStageConnection WorldCacheStage::getOutputConnection(size_t id)
	{
		if (id >= WORLDCACHE_STAGE_CONNECTION_PREPARED && id < WORLDCACHE_STAGE_CONNECTION_PREPARED + CACHE_BUFFER_COUNT)
		{
			return { m_prepareNode, id - WORLDCACHE_STAGE_CONNECTION_PREPARED };
		}
		if (id >= WORLDCACHE_STAGE_CONNECTION_UPDATED && id < WORLDCACHE_STAGE_CONNECTION_UPDATED + CACHE_BUFFER_COUNT)
		{
			return { m_updateNode, id - WORLDCACHE_STAGE_CONNECTION_UPDATED };
		}
		if (id >= WORLDCACHE_STAGE_CONNECTION_FINISHED && id < WORLDCACHE_STAGE_CONNECTION_FINISHED + CACHE_BUFFER_COUNT)
		{
			return { m_freeNode, id - WORLDCACHE_STAGE_CONNECTION_FINISHED };
		}
		assert(false && "Stage connection id not recognized");
		return {};
	}

	void WorldCacheStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		if (id == WORLDCACHE_STAGE_CONNECTION_ENVIRONMENT)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_updateNode, UPDATE_SLOT_ENVIRONMENT);
		}
		else if (id >= WORLDCACHE_STAGE_CONNECTION_UPDATE_REQUESTED && id < WORLDCACHE_STAGE_CONNECTION_UPDATE_REQUESTED + CACHE_BUFFER_COUNT)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_countNode, id - WORLDCACHE_STAGE_CONNECTION_UPDATE_REQUESTED);
		}
		else if (id >= WORLDCACHE_STAGE_CONNECTION_REQUESTED && id < WORLDCACHE_STAGE_CONNECTION_REQUESTED + CACHE_BUFFER_COUNT)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_freeNode, id - WORLDCACHE_STAGE_CONNECTION_REQUESTED);
		}
		else
		{
			assert(false && "Stage connection id not recognized");
		}
	}
}
