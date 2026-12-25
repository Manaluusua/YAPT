#include <RealtimeRenderer/ShadowAtlasStage.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/ShadowViewManager.h>
#include <RealtimeRenderer/ShadowPoseStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>
#include <Common/Logger.h>
#include <stdio.h>

namespace YAPT
{
	namespace
	{
		enum MaintenanceSlots { MAINTENANCE_SLOT_HEADERS, MAINTENANCE_SLOT_TABLES, MAINTENANCE_SLOT_META, MAINTENANCE_SLOT_FREE_STACK, MAINTENANCE_SLOT_STATE, MAINTENANCE_SLOT_COUNT };
		enum PrepareSlots { PREPARE_SLOT_REQUESTS, PREPARE_SLOT_HEADERS, PREPARE_SLOT_TABLES, PREPARE_SLOT_META, PREPARE_SLOT_FREE_STACK, PREPARE_SLOT_STATE, PREPARE_SLOT_COUNT };
		enum InvalidateSlots { INVALIDATE_SLOT_HEADERS, INVALIDATE_SLOT_SHADOW_VIEWS, INVALIDATE_SLOT_COUNT };
		enum ClassifySlots { CLASSIFY_SLOT_REQUESTS, CLASSIFY_SLOT_HEADERS, CLASSIFY_SLOT_TABLES, CLASSIFY_SLOT_STATE, CLASSIFY_SLOT_SCRATCH, CLASSIFY_SLOT_RENDER_LIST, CLASSIFY_SLOT_COUNT };
		enum AllocateSlots { ALLOCATE_SLOT_SCRATCH, ALLOCATE_SLOT_HEADERS, ALLOCATE_SLOT_TABLES, ALLOCATE_SLOT_META, ALLOCATE_SLOT_FREE_STACK, ALLOCATE_SLOT_STATE, ALLOCATE_SLOT_RENDER_LIST, ALLOCATE_SLOT_RENDER_MASKS, ALLOCATE_SLOT_COUNT };
		enum FinalizeSlots { FINALIZE_SLOT_STATE, FINALIZE_SLOT_COUNT };

		const uint64_t STATS_INTERVAL_IN_FRAMES = 30;
		const size_t STATS_OFFSET_IN_BYTES = SHADOW_ALLOC_STATS * sizeof(uint32_t);
		const size_t STATS_SIZE_IN_BYTES = SHADOW_ALLOC_STATS_COUNT * sizeof(uint32_t);

		const size_t PERSISTENT_SIZES[] =
		{
			size_t(SHADOW_MAX_TILES) * SHADOW_TILE_HEADER_SIZE_IN_BYTES,
			size_t(SHADOW_MAX_TILES) * SHADOW_TILE_PAGE_TABLES_SIZE_IN_BYTES,
			size_t(SHADOW_MAX_POOL_PAGES) * SHADOW_PAGE_META_SIZE_IN_BYTES,
			size_t(SHADOW_MAX_POOL_PAGES) * sizeof(uint32_t),
			size_t(SHADOW_ALLOC_STATE_UINTS) * sizeof(uint32_t)
		};
		const char* const PERSISTENT_NAMES[] = { "Realtime Shadow Tile Headers", "Realtime Shadow Page Tables", "Realtime Shadow Page Meta", "Realtime Shadow Free Pages", "Realtime Shadow Allocation State" };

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

	ShadowAtlasStage::ShadowAtlasStage(RealtimeSceneResources* sceneResources, ShadowViewManager* shadowViews)
		:m_maintenanceNode(nullptr),
		m_invalidateNode(nullptr),
		m_invalidatePushConstants{},
		m_sceneResources(sceneResources),
		m_shadowViews(shadowViews),
		m_prepareNode(nullptr),
		m_classifyNode(nullptr),
		m_allocateNode(nullptr),
		m_finalizeNode(nullptr),
		m_tileScratch(YAPT_NULL_HANDLE),
		m_renderList(YAPT_NULL_HANDLE),
		m_renderMasks(YAPT_NULL_HANDLE),
		m_pushConstants{},
		m_sliceCount(1),
		m_compiledSliceCount(0),
		m_needsInit(true),
		m_initThisFrame(false),
		m_growThisFrame(false),
		m_growRequested(false),
		m_growPending(false),
		m_statsReadback(YAPT_NULL_HANDLE),
		m_statsFence(InvalidFenceHandle),
		m_lastStatsFrame(0)
	{
		for (BufferHandle& buffer : m_persistent)
		{
			buffer = YAPT_NULL_HANDLE;
		}
		for (TextureHandle& texture : m_sliceTextures)
		{
			texture = YAPT_NULL_HANDLE;
		}
	}

	ShadowAtlasStage::~ShadowAtlasStage()
	{

	}

	void ShadowAtlasStage::initialize(const InitializeData& data)
	{
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		PostProcessComputePassUtility* passes[] = { &m_initPass, &m_growPass, &m_preparePass, &m_classifyPass, &m_allocatePass, &m_finalizePass, &m_invalidatePass };
		const char* const pipelines[] = { "realtimeShadowInitPool", "realtimeShadowGrowPool", "realtimeShadowPrepareTiles", "realtimeShadowClassifyPages", "realtimeShadowAllocatePages", "realtimeShadowFinalizeAllocation", "realtimeShadowInvalidate" };
		for (size_t i = 0; i < (size_t)countOf(passes); ++i)
		{
			passes[i]->init(getRenderer(), shaders->getShaderPipeline(pipelines[i]));
			passes[i]->createPipelineState();
		}
		PrefixSumDesc bucketSumsDesc = {};
		bucketSumsDesc.name = "shadowPriorityBuckets";
		bucketSumsDesc.maxCount = SHADOW_ALLOC_BUCKET_SUMS_COUNT;
		bucketSumsDesc.inPlace = true;
		m_bucketSums.initialize(getRenderer(), bucketSumsDesc);

		CRendererConfiguration& config = getRenderer()->getConcreteRendererConfiguration();
		m_maxSlicesVar = config.getIntVariable(RVARNAME_REALTIME_SHADOWS_MAX_POOL_SLICES);
		m_retentionVar = config.getIntVariable(RVARNAME_REALTIME_SHADOWS_CACHE_RETENTION_FRAMES);
		m_pageBudgetVar = config.getIntVariable(RVARNAME_REALTIME_SHADOWS_PAGE_UPDATE_BUDGET);
		m_staggerEnableVar = config.getOptionsVariable(RVARNAME_REALTIME_SHADOWS_STAGGER_ENABLE);
		m_staggerDistanceVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_STAGGER_DISTANCE_PER_FRAME);
		m_staggerMaxDelayVar = config.getIntVariable(RVARNAME_REALTIME_SHADOWS_STAGGER_MAX_DELAY);
		m_logStatsVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_SHADOWS_LOG_STATS);
		m_sliceCount = 1;
		m_needsInit = true;
		createSliceTexture(0);
	}

	void ShadowAtlasStage::createSliceTexture(uint32_t slice)
	{
		char name[64];
		snprintf(name, sizeof(name), "Realtime Shadow Pool Slice %u", slice);
		TextureDesc desc(ResourceDimension::TEXTURE_2D, ResourceFormat::D32_SFLOAT, RESOURCE_USAGE_DEPTH_STENCIL_TEXTURE | RESOURCE_USAGE_SAMPLED_TEXTURE,
			SHADOW_POOL_SLICE_SIZE, SHADOW_POOL_SLICE_SIZE, 1, 1, MemoryType::DEFAULT, depthClearValue(), true);
		m_sliceTextures[slice] = Gfx::createTexture(getRenderer()->getGfxHandle(), desc, ResourceStateDescription::defaultInitialResourceState(), name);
	}

	uint32_t ShadowAtlasStage::getMaxSliceCount() const
	{
		return (uint32_t)glm::clamp(m_maxSlicesVar.get(), 1, (int32_t)SHADOW_MAX_POOL_SLICES);
	}

	//before prepare: applies the slice count of this frame, so the graph can be recompiled for it
	bool ShadowAtlasStage::needsRecompile()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		uint32_t maxSlices = getMaxSliceCount();
		if (m_sliceCount > maxSlices)
		{
			//shrinking moves pages that are in use: start over
			for (uint32_t slice = maxSlices; slice < m_sliceCount; ++slice)
			{
				Gfx::destroyTexture(gfx, m_sliceTextures[slice]);
				m_sliceTextures[slice] = YAPT_NULL_HANDLE;
			}
			m_sliceCount = maxSlices;
			m_needsInit = true;
			m_growPending = false;
		}
		else if (m_growRequested && m_sliceCount < maxSlices)
		{
			createSliceTexture(m_sliceCount);
			++m_sliceCount;
			m_growPending = true;
			YAPT_LOG_DEBUG("Realtime shadows: the page pool grows to %u slices (%u pages)", m_sliceCount, getPoolPageCount());
		}
		m_growRequested = false;
		return m_sliceCount != m_compiledSliceCount;
	}

	void ShadowAtlasStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		m_compiledSliceCount = m_sliceCount;
		{
			RenderGraphNodeSlotDefinition slotdefs[MAINTENANCE_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE) };
			m_maintenanceNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ShadowAtlasStage*>(usrData)->executeMaintenance(execContext);
				}, this, "shadowPoolMaintenanceNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[PREPARE_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE),
				storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE) };
			m_prepareNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ShadowAtlasStage* stage = static_cast<ShadowAtlasStage*>(usrData);
					stage->executePerTile(stage->m_preparePass, execContext);
				}, this, "shadowPrepareTilesNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[INVALIDATE_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ) };
			m_invalidateNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ShadowAtlasStage*>(usrData)->executeInvalidate(execContext);
				}, this, "shadowInvalidatePagesNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[CLASSIFY_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE),
				storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE) };
			m_classifyNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ShadowAtlasStage* stage = static_cast<ShadowAtlasStage*>(usrData);
					stage->executePerTile(stage->m_classifyPass, execContext);
				}, this, "shadowClassifyPagesNode");
		}
		m_bucketSums.createNodes(graph);
		{
			RenderGraphNodeSlotDefinition slotdefs[ALLOCATE_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE),
				storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_WRITE) };
			m_allocateNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ShadowAtlasStage* stage = static_cast<ShadowAtlasStage*>(usrData);
					stage->executePerTile(stage->m_allocatePass, execContext);
				}, this, "shadowAllocatePagesNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[FINALIZE_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ_WRITE) };
			m_finalizeNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ShadowAtlasStage*>(usrData)->executeFinalize(execContext);
				}, this, "shadowFinalizeAllocationNode");
		}

		//the tile headers and the allocation state go through ShadowRequestStage between maintenance and prepare, see the connections
		graph->createEdge(m_maintenanceNode, MAINTENANCE_SLOT_TABLES, m_prepareNode, PREPARE_SLOT_TABLES);
		graph->createEdge(m_maintenanceNode, MAINTENANCE_SLOT_META, m_prepareNode, PREPARE_SLOT_META);
		graph->createEdge(m_maintenanceNode, MAINTENANCE_SLOT_FREE_STACK, m_prepareNode, PREPARE_SLOT_FREE_STACK);

		graph->createEdge(m_prepareNode, PREPARE_SLOT_HEADERS, m_invalidateNode, INVALIDATE_SLOT_HEADERS);
		graph->createEdge(m_invalidateNode, INVALIDATE_SLOT_HEADERS, m_classifyNode, CLASSIFY_SLOT_HEADERS);
		graph->createEdge(m_prepareNode, PREPARE_SLOT_TABLES, m_classifyNode, CLASSIFY_SLOT_TABLES);
		graph->createEdge(m_prepareNode, PREPARE_SLOT_STATE, m_classifyNode, CLASSIFY_SLOT_STATE);

		RenderStageConnection sums = m_bucketSums.getInput(PrefixSumUtility::CONNECTION_VALUES);
		graph->createEdge(m_classifyNode, CLASSIFY_SLOT_STATE, sums.node, sums.slot);
		sums = m_bucketSums.getOutput(PrefixSumUtility::CONNECTION_SUMS);
		graph->createEdge(sums.node, sums.slot, m_allocateNode, ALLOCATE_SLOT_STATE);

		graph->createEdge(m_classifyNode, CLASSIFY_SLOT_HEADERS, m_allocateNode, ALLOCATE_SLOT_HEADERS);
		graph->createEdge(m_classifyNode, CLASSIFY_SLOT_TABLES, m_allocateNode, ALLOCATE_SLOT_TABLES);
		graph->createEdge(m_classifyNode, CLASSIFY_SLOT_SCRATCH, m_allocateNode, ALLOCATE_SLOT_SCRATCH);
		graph->createEdge(m_classifyNode, CLASSIFY_SLOT_RENDER_LIST, m_allocateNode, ALLOCATE_SLOT_RENDER_LIST);
		graph->createEdge(m_prepareNode, PREPARE_SLOT_META, m_allocateNode, ALLOCATE_SLOT_META);
		graph->createEdge(m_prepareNode, PREPARE_SLOT_FREE_STACK, m_allocateNode, ALLOCATE_SLOT_FREE_STACK);
		graph->createEdge(m_allocateNode, ALLOCATE_SLOT_STATE, m_finalizeNode, FINALIZE_SLOT_STATE);

		//the persistent state carries over to the next frame
		graph->markSlotUsedAfterGraph(m_allocateNode, ALLOCATE_SLOT_TABLES);
		graph->markSlotUsedAfterGraph(m_allocateNode, ALLOCATE_SLOT_META);
		graph->markSlotUsedAfterGraph(m_allocateNode, ALLOCATE_SLOT_FREE_STACK);
		graph->markSlotUsedAfterGraph(m_finalizeNode, FINALIZE_SLOT_STATE);
	}

	void ShadowAtlasStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraph* graph = getGraph();
		GfxApiHandle gfx = getRenderer()->getGfxHandle();

		//read back for the stats
		RenderGraphResourceId stateId = m_maintenanceNode->getRenderGraphResourceIdForSlot(MAINTENANCE_SLOT_STATE);
		graph->markExtraUsageFlagsForResource(stateId, RESOURCE_USAGE_COPY_SOURCE);

		for (size_t i = 0; i < PERSISTENT_COUNT; ++i)
		{
			RenderGraphResourceId id = m_maintenanceNode->getRenderGraphResourceIdForSlot(i);
			if (m_persistent[i] == YAPT_NULL_HANDLE)
			{
				BufferDesc desc(graph->getRenderGraphResourceDescription(id).resourceUsage | RESOURCE_USAGE_COPY_SOURCE, PERSISTENT_SIZES[i]);
				m_persistent[i] = Gfx::createBuffer(gfx, desc, ResourceStateDescription::defaultInitialResourceState(), PERSISTENT_NAMES[i]);
			}
			graph->setRenderGraphResourceBuffer(id, m_persistent[i]);
		}

		RenderGraphResourceId scratchId = m_classifyNode->getRenderGraphResourceIdForSlot(CLASSIFY_SLOT_SCRATCH);
		m_tileScratch = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(scratchId).resourceUsage, size_t(SHADOW_MAX_TILES) * SHADOW_TILE_SCRATCH_SIZE_IN_BYTES), "Realtime Shadow Tile Scratch");
		graph->setRenderGraphResourceBuffer(scratchId, m_tileScratch);

		RenderGraphResourceId renderListId = m_classifyNode->getRenderGraphResourceIdForSlot(CLASSIFY_SLOT_RENDER_LIST);
		size_t renderListSize = SHADOW_RENDER_LIST_HEADER_SIZE_IN_BYTES + size_t(SHADOW_MAX_POOL_PAGES) * SHADOW_RENDER_LIST_ENTRY_SIZE_IN_BYTES;
		m_renderList = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(renderListId).resourceUsage, renderListSize), "Realtime Shadow Render List");
		graph->setRenderGraphResourceBuffer(renderListId, m_renderList);

		RenderGraphResourceId renderMasksId = m_allocateNode->getRenderGraphResourceIdForSlot(ALLOCATE_SLOT_RENDER_MASKS);
		m_renderMasks = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(renderMasksId).resourceUsage, size_t(SHADOW_MAX_TILES) * SHADOW_TILE_RENDER_MASK_SIZE_IN_BYTES), "Realtime Shadow Tile Render Masks");
		graph->setRenderGraphResourceBuffer(renderMasksId, m_renderMasks);

		m_bucketSums.onRenderGraphCompiled(data.renderGraphLifetimeResources);
	}

	void ShadowAtlasStage::shutdown()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_initPass.deinit();
		m_growPass.deinit();
		m_preparePass.deinit();
		m_invalidatePass.deinit();
		m_classifyPass.deinit();
		m_bucketSums.shutdown();
		m_allocatePass.deinit();
		m_finalizePass.deinit();
		for (BufferHandle& buffer : m_persistent)
		{
			if (buffer != YAPT_NULL_HANDLE)
			{
				Gfx::destroyBuffer(gfx, buffer);
				buffer = YAPT_NULL_HANDLE;
			}
		}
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
		for (TextureHandle& texture : m_sliceTextures)
		{
			if (texture != YAPT_NULL_HANDLE)
			{
				Gfx::destroyTexture(gfx, texture);
				texture = YAPT_NULL_HANDLE;
			}
		}
	}

	JobHandle ShadowAtlasStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ShadowAtlasStage::update(const UpdateData& data)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderGraph* graph = getGraph();

		m_initThisFrame = m_needsInit;
		m_growThisFrame = !m_needsInit && m_growPending;
		m_needsInit = false;
		m_growPending = false;
		m_pushConstants.growFirstPage = m_initThisFrame ? 0u : (m_sliceCount - 1) * SHADOW_POOL_SLICE_PAGES;
		m_pushConstants.growCount = m_initThisFrame ? m_sliceCount * SHADOW_POOL_SLICE_PAGES : (m_growThisFrame ? SHADOW_POOL_SLICE_PAGES : 0u);
		m_pushConstants.frameIndex = (uint32_t)getRenderer()->getFrameIndex();
		m_pushConstants.poolPageCount = getPoolPageCount();
		m_pushConstants.retentionFrames = (uint32_t)glm::max(m_retentionVar.get(), 0);
		m_pushConstants.canGrow = m_sliceCount < getMaxSliceCount() ? 1 : 0;
		m_pushConstants.pageBudget = m_pageBudgetVar.get() > 0 ? (uint32_t)m_pageBudgetVar.get() : ~0u;
		m_pushConstants.staggerDistance = m_staggerEnableVar.get() != 0 ? m_staggerDistanceVar.get() : 0.f;
		m_pushConstants.staggerMaxDelay = (uint32_t)glm::max(m_staggerMaxDelayVar.get(), 0);

		BufferViewHandle views[PERSISTENT_COUNT];
		for (size_t i = 0; i < PERSISTENT_COUNT; ++i)
		{
			views[i] = getRawView(gfx, m_persistent[i]);
		}
		BufferViewHandle requests = getRawView(gfx, graph->getBufferFromNodeSlot(m_prepareNode->getSortedIndex(), PREPARE_SLOT_REQUESTS));
		BufferViewHandle scratch = getRawView(gfx, m_tileScratch);
		BufferViewHandle renderList = getRawView(gfx, m_renderList);
		BufferViewHandle renderMasks = getRawView(gfx, m_renderMasks);

		DescriptorSetUpdate headers = { 32, 0, 1, DescriptorPtr(&views[PERSISTENT_TILE_HEADERS]) };
		DescriptorSetUpdate tables = { 33, 0, 1, DescriptorPtr(&views[PERSISTENT_PAGE_TABLES]) };
		DescriptorSetUpdate meta = { 34, 0, 1, DescriptorPtr(&views[PERSISTENT_PAGE_META]) };
		DescriptorSetUpdate freeStack = { 35, 0, 1, DescriptorPtr(&views[PERSISTENT_FREE_STACK]) };
		DescriptorSetUpdate state = { 36, 0, 1, DescriptorPtr(&views[PERSISTENT_ALLOC_STATE]) };
		DescriptorSetUpdate list = { 37, 0, 1, DescriptorPtr(&renderList) };
		DescriptorSetUpdate tileScratch = { 38, 0, 1, DescriptorPtr(&scratch) };
		DescriptorSetUpdate tileRequests = { 31, 0, 1, DescriptorPtr(&requests) };
		DescriptorSetUpdate tileRenderMasks = { 40, 0, 1, DescriptorPtr(&renderMasks) };
		{
			DescriptorSetUpdate updates[] = { headers, tables, meta, freeStack, state };
			m_initPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = { meta, freeStack, state };
			m_growPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = { tileRequests, headers, tables, meta, freeStack, state };
			m_preparePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = { tileRequests, headers, tables, state, list, tileScratch };
			m_classifyPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = { headers, tables, meta, freeStack, state, list, tileScratch, tileRenderMasks };
			m_allocatePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = { state };
			m_finalizePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			BufferViewHandle invalidations = m_sceneResources->getShadowInvalidationsView();
			BufferViewHandle shadowViews = ShadowPoseStage::getViewsView(gfx, graph->getBufferFromNodeSlot(m_invalidateNode->getSortedIndex(), INVALIDATE_SLOT_SHADOW_VIEWS));
			DescriptorSetUpdate updates[] = { headers, { 49, 0, 1, DescriptorPtr(&invalidations) }, { 28, 0, 1, DescriptorPtr(&shadowViews) } };
			m_invalidatePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		m_invalidatePushConstants.invalidationCount = m_sceneResources->getShadowInvalidationCount();
		m_invalidatePushConstants.viewCount = m_shadowViews->getViewCount();
		m_bucketSums.update(SHADOW_ALLOC_BUCKET_SUMS_COUNT, SHADOW_ALLOC_BUCKET_SUMS * sizeof(uint32_t), SHADOW_ALLOC_BUCKET_SUMS * sizeof(uint32_t));
		return {};
	}

	void ShadowAtlasStage::executeMaintenance(const RenderGraphNodeExecutionContext& execContext)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		if (m_initThisFrame)
		{
			uint32_t threads = glm::max((uint32_t)SHADOW_MAX_TILES, (uint32_t)SHADOW_MAX_POOL_PAGES);
			m_initPass.bindForDispatch(execContext.cmdBuffer);
			m_initPass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
			Gfx::dispatch(gfx, execContext.cmdBuffer, (threads + SHADOW_TILE_GROUP_SIZE - 1) / SHADOW_TILE_GROUP_SIZE, 1, 1);
		}
		else if (m_growThisFrame)
		{
			m_growPass.bindForDispatch(execContext.cmdBuffer);
			m_growPass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
			Gfx::dispatch(gfx, execContext.cmdBuffer, (m_pushConstants.growCount + SHADOW_TILE_GROUP_SIZE - 1) / SHADOW_TILE_GROUP_SIZE, 1, 1);
		}
	}

	void ShadowAtlasStage::executeInvalidate(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_invalidatePushConstants.invalidationCount == 0 || m_invalidatePushConstants.viewCount == 0)
		{
			return;
		}
		m_invalidatePass.bindForDispatch(execContext.cmdBuffer);
		m_invalidatePass.pushConstants(execContext.cmdBuffer, &m_invalidatePushConstants, sizeof(m_invalidatePushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, (m_invalidatePushConstants.invalidationCount + SHADOW_TILE_GROUP_SIZE - 1) / SHADOW_TILE_GROUP_SIZE,
			glm::min(m_invalidatePushConstants.viewCount, 65535u), 1);
	}

	void ShadowAtlasStage::executePerTile(PostProcessComputePassUtility& pass, const RenderGraphNodeExecutionContext& execContext)
	{
		pass.bindForDispatch(execContext.cmdBuffer);
		pass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, (SHADOW_MAX_TILES + SHADOW_TILE_GROUP_SIZE - 1) / SHADOW_TILE_GROUP_SIZE, 1, 1);
	}

	void ShadowAtlasStage::executeFinalize(const RenderGraphNodeExecutionContext& execContext)
	{
		m_finalizePass.bindForDispatch(execContext.cmdBuffer);
		m_finalizePass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, 1, 1, 1);
	}

	void ShadowAtlasStage::afterSubmit()
	{
		updateStats();
	}

	//every STATS_INTERVAL_IN_FRAMES the last finished frame's stats are read back: failed allocations, or levels that were biased
	//because of them, grow the pool
	void ShadowAtlasStage::updateStats()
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

			uint32_t stats[SHADOW_ALLOC_STATS_COUNT];
			memcpy(stats, Gfx::map(gfx, m_statsReadback, 0, STATS_SIZE_IN_BYTES), STATS_SIZE_IN_BYTES);
			Gfx::unmap(gfx, m_statsReadback, 0, 0);

			uint32_t freeCount = stats[0];
			uint32_t requested = stats[1];
			uint32_t allocated = stats[2];
			uint32_t failed = stats[3];
			uint32_t tilesRequested = stats[4];
			uint32_t released = stats[5];
			uint32_t redrawn = stats[8];
			uint32_t deferred = stats[9];
			uint32_t waiting = stats[10];
			uint32_t levelBias = stats[11];
			uint32_t mapped = stats[6];
			uint32_t poolPages = stats[7];
			//with more than a quarter free the bias goes back by itself
			if (failed > 0 || (levelBias > 0 && freeCount <= poolPages / 4))
			{
				m_growRequested = true;
			}
			if (m_logStatsVar.get() != 0)
			{
				YAPT_LOG_DEBUG("Realtime shadows: %u / %u pool pages mapped (%u free), %u tiles requested, %u pages requested, %u allocated, %u failed, %u released, %u rendered again, %u over budget, %u waiting, level bias %.2f",
					mapped, poolPages, freeCount, tilesRequested, requested, allocated, failed, released, redrawn, deferred, waiting, float(levelBias) / SHADOW_LEVEL_BIAS_ONE);
			}
		}

		uint64_t frame = getRenderer()->getFrameIndex();
		if (frame - m_lastStatsFrame < STATS_INTERVAL_IN_FRAMES)
		{
			return;
		}
		m_lastStatsFrame = frame;

		if (m_statsReadback == YAPT_NULL_HANDLE)
		{
			m_statsReadback = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, STATS_SIZE_IN_BYTES, MemoryType::CPU_MAPPABLE_READBACK), ResourceStateDescription::defaultInitialResourceState(), "Realtime Shadow Stats Readback");
		}

		BufferReadbackDefinition copy;
		copy.src = m_persistent[PERSISTENT_ALLOC_STATE];
		copy.dst = m_statsReadback;
		copy.def = { STATS_OFFSET_IN_BYTES, 0, STATS_SIZE_IN_BYTES };

		ReadbackDefinitions defs = {};
		defs.bufferReadbackDefinitions = &copy;
		defs.bufferReadbackCount = 1;

		m_statsFence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
		Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_statsFence);
	}

	RenderStageConnection ShadowAtlasStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS_TO_REQUESTS:
			conn = { m_maintenanceNode, MAINTENANCE_SLOT_HEADERS };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE_TO_REQUESTS:
			conn = { m_maintenanceNode, MAINTENANCE_SLOT_STATE };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS:
			conn = { m_allocateNode, ALLOCATE_SLOT_HEADERS };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE:
			conn = { m_finalizeNode, FINALIZE_SLOT_STATE };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_TILE_SCRATCH:
			conn = { m_allocateNode, ALLOCATE_SLOT_SCRATCH };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_PAGE_TABLES:
			conn = { m_allocateNode, ALLOCATE_SLOT_TABLES };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_PAGE_META:
			conn = { m_allocateNode, ALLOCATE_SLOT_META };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_RENDER_LIST:
			conn = { m_allocateNode, ALLOCATE_SLOT_RENDER_LIST };
			break;
		case SHADOWATLAS_STAGE_CONNECTION_TILE_RENDER_MASKS:
			conn = { m_allocateNode, ALLOCATE_SLOT_RENDER_MASKS };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void ShadowAtlasStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case SHADOWATLAS_STAGE_CONNECTION_TILE_REQUESTS:
			getGraph()->createEdge(connection.node, connection.slot, m_prepareNode, PREPARE_SLOT_REQUESTS);
			getGraph()->createEdge(connection.node, connection.slot, m_classifyNode, CLASSIFY_SLOT_REQUESTS);
			break;
		case SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS_FROM_REQUESTS:
			getGraph()->createEdge(connection.node, connection.slot, m_prepareNode, PREPARE_SLOT_HEADERS);
			break;
		case SHADOWATLAS_STAGE_CONNECTION_SHADOW_VIEWS:
			getGraph()->createEdge(connection.node, connection.slot, m_invalidateNode, INVALIDATE_SLOT_SHADOW_VIEWS);
			break;
		case SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE_FROM_REQUESTS:
			getGraph()->createEdge(connection.node, connection.slot, m_prepareNode, PREPARE_SLOT_STATE);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
