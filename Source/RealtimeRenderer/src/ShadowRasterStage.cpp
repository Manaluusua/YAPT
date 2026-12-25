#include <RealtimeRenderer/ShadowRasterStage.h>
#include <RealtimeRenderer/ShadowAtlasStage.h>
#include <RealtimeRenderer/ShadowViewManager.h>
#include <RealtimeRenderer/ShadowPoseStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>
#include <Common/Logger.h>
#include <cullingTypes.h>
#include <stdio.h>

namespace YAPT
{
	namespace
	{
		enum ViewWorkSlots { VW_SLOT_RENDER_LIST, VW_SLOT_RENDER_MASKS, VW_SLOT_VIEW_RECTS, VW_SLOT_CHUNKS, VW_SLOT_BUILD_ARGS, VW_SLOT_DRAW_STATE, VW_SLOT_SHADOW_VIEWS, VW_SLOT_COUNT };
		enum CullSlots { CULL_SLOT_VIEW_RECTS, CULL_SLOT_CHUNKS, CULL_SLOT_BUILD_ARGS, CULL_SLOT_SHADOW_VIEWS, CULL_SLOT_COUNT };
		enum BuildSlots { BUILD_SLOT_CHUNKS, BUILD_SLOT_BUILD_ARGS, BUILD_SLOT_VIEW_RECTS, BUILD_SLOT_RENDER_MASKS, BUILD_SLOT_HEADERS, BUILD_SLOT_TABLES, BUILD_SLOT_DRAW_ARGS, BUILD_SLOT_DRAW_RECORDS, BUILD_SLOT_DRAW_STATE, BUILD_SLOT_SHADOW_VIEWS, BUILD_SLOT_COUNT };
		enum SliceSlots { SLICE_SLOT_DEPTH, SLICE_SLOT_DRAW_ARGS, SLICE_SLOT_DRAW_STATE, SLICE_SLOT_DRAW_RECORDS, SLICE_SLOT_RENDER_LIST, SLICE_SLOT_SHADOW_VIEWS, SLICE_SLOT_COUNT };

		const uint32_t MIN_REGION_CAPACITY = 16384;
		const uint32_t MIN_CHUNK_CAPACITY = 4096;
		const size_t NEEDED_READBACK_SIZE = SHADOW_DRAW_STATE_CLEAR_ARGS_OFFSET + SHADOW_CASTER_CHUNK_HEADER_SIZE_IN_BYTES;

		RenderGraphBufferSlotDefinition storage(AccessFlags access, ShaderStages stages = SHADERSTAGE_COMPUTE)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, access, stages);
		}

		RenderGraphBufferSlotDefinition indirectArgs(ShaderStages stages = SHADERSTAGE_COMPUTE)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, stages);
		}

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}

		uint32_t growCapacity(uint32_t needed)
		{
			return needed + needed / 4;
		}
	}

	ShadowRasterStage::ShadowRasterStage(RealtimeSceneResources* sceneResources, ShadowViewManager* shadowViews, const ShadowAtlasStage* shadowAtlas)
		:m_sceneResources(sceneResources),
		m_shadowViews(shadowViews),
		m_atlas(shadowAtlas),
		m_viewWorkNode(nullptr),
		m_cullNode(nullptr),
		m_buildNode(nullptr),
		m_sliceNodeCount(0),
		m_psoRenderPassSignature(0),
		m_clearDescSet(YAPT_NULL_HANDLE),
		m_drawDescSet(YAPT_NULL_HANDLE),
		m_buildArgs(YAPT_NULL_HANDLE),
		m_drawState(YAPT_NULL_HANDLE),
		m_regionCapacity(MIN_REGION_CAPACITY),
		m_chunkCapacity(MIN_CHUNK_CAPACITY),
		m_cullPushConstants{},
		m_drawPushConstants{},
		m_nextNeededReadback(0)
	{
		for (RenderNode*& node : m_sliceNodes)
		{
			node = nullptr;
		}
		for (GraphicsPipelineStateHandle& pso : m_psos)
		{
			pso = YAPT_NULL_HANDLE;
		}
		for (float& bias : m_psoSlopeBias)
		{
			bias = 0.f;
		}
	}

	ShadowRasterStage::~ShadowRasterStage()
	{

	}

	void ShadowRasterStage::initialize(const InitializeData& data)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		PostProcessComputePassUtility* passes[] = { &m_viewWorkPass, &m_cullPass, &m_buildPass };
		const char* const pipelines[] = { "realtimeShadowViewWork", "realtimeShadowCullCasters", "realtimeShadowBuildDraws" };
		for (size_t i = 0; i < (size_t)countOf(passes); ++i)
		{
			passes[i]->init(getRenderer(), shaders->getShaderPipeline(pipelines[i]));
			passes[i]->createPipelineState();
		}

		{
			const ShaderLibrary::ShaderPipelineInfo* info = shaders->getShaderPipeline("realtimeShadowClearPages");
			m_clearLayout.initFromShaderReflection(gfx, info->reflection);
			m_clearLayout.compile();
			m_clearPsoDesc.setDefaults(0);
			m_clearPsoDesc.rasterizerStateDescription.cullMode = CullMode::NONE;
			m_clearPsoDesc.depthStencilState.depthTestEnable = true;
			m_clearPsoDesc.depthStencilState.depthWriteEnable = true;
			m_clearPsoDesc.depthStencilState.depthCompareOp = CompareOp::ALWAYS;
			m_clearPsoDesc.setupShaderStages(info);
			m_clearPsoDesc.pipelineDesc.pipelineLayout = m_clearLayout.getPipelineLayoutHandle();
		}
		{
			BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
			BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
			const ShaderLibrary::ShaderPipelineInfo* info = shaders->getShaderPipeline("realtimeShadowRaster");
			m_drawLayout.initFromShaderReflection(gfx, info->reflection);
			m_drawLayout.setExplicitDescriptorSetLayout(1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout());
			m_drawLayout.setExplicitDescriptorSetLayout(2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout());
			m_drawLayout.compile();
			m_drawPsoDesc.setDefaults(0);
			m_drawPsoDesc.rasterizerStateDescription.cullMode = CullMode::NONE;
			m_drawPsoDesc.depthStencilState.depthTestEnable = true;
			m_drawPsoDesc.depthStencilState.depthWriteEnable = true;
			m_drawPsoDesc.setupShaderStages(info);
			m_drawPsoDesc.pipelineDesc.pipelineLayout = m_drawLayout.getPipelineLayoutHandle();
		}

		m_viewRects.init(gfx, "Realtime Shadow View Rects", 0, SHADOW_VIEW_RECT_SIZE_IN_BYTES, 64);
		m_chunks.init(gfx, "Realtime Shadow Caster Chunks", SHADOW_CASTER_CHUNK_HEADER_SIZE_IN_BYTES, SHADOW_CASTER_CHUNK_SIZE_IN_BYTES, MIN_CHUNK_CAPACITY);
		m_drawArgs.init(gfx, "Realtime Shadow Draw Args", 0, sizeof(DrawIndirectArguments), SHADOW_DRAW_REGIONS * MIN_REGION_CAPACITY);
		m_drawRecords.init(gfx, "Realtime Shadow Draw Records", 0, SHADOW_DRAW_RECORD_SIZE_IN_BYTES, SHADOW_DRAW_REGIONS * MIN_REGION_CAPACITY);

		m_neededReadbacks.resize(getRenderer()->getPipelineLength() + 1);
		for (NeededReadback& readback : m_neededReadbacks)
		{
			readback.buffer = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, NEEDED_READBACK_SIZE, MemoryType::CPU_MAPPABLE_READBACK), ResourceStateDescription::defaultInitialResourceState(), "Realtime Shadow Needed Draws Readback");
		}

		CRendererConfiguration& config = getRenderer()->getConcreteRendererConfiguration();
		m_constantBiasVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_CONSTANT_BIAS);
		m_directionalSlopeBiasVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_SLOPE_BIAS);
		m_localSlopeBiasVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_LOCAL_SLOPE_BIAS);
	}

	void ShadowRasterStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		{
			RenderGraphNodeSlotDefinition slotdefs[VW_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_WRITE),
				storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_READ) };
			m_viewWorkNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ShadowRasterStage*>(usrData)->executeViewWork(execContext);
				}, this, "shadowViewWorkNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[CULL_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ) };
			m_cullNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ShadowRasterStage*>(usrData)->executeCull(execContext);
				}, this, "shadowCullCastersNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[BUILD_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ), indirectArgs(), storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ),
				storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ) };
			m_buildNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ShadowRasterStage*>(usrData)->executeBuild(execContext);
				}, this, "shadowBuildDrawsNode");
		}

		graph->createEdge(m_viewWorkNode, VW_SLOT_VIEW_RECTS, m_cullNode, CULL_SLOT_VIEW_RECTS);
		graph->createEdge(m_viewWorkNode, VW_SLOT_CHUNKS, m_cullNode, CULL_SLOT_CHUNKS);
		graph->createEdge(m_viewWorkNode, VW_SLOT_BUILD_ARGS, m_cullNode, CULL_SLOT_BUILD_ARGS);
		graph->createEdge(m_cullNode, CULL_SLOT_VIEW_RECTS, m_buildNode, BUILD_SLOT_VIEW_RECTS);
		graph->createEdge(m_cullNode, CULL_SLOT_CHUNKS, m_buildNode, BUILD_SLOT_CHUNKS);
		graph->createEdge(m_cullNode, CULL_SLOT_BUILD_ARGS, m_buildNode, BUILD_SLOT_BUILD_ARGS);
		graph->createEdge(m_viewWorkNode, VW_SLOT_DRAW_STATE, m_buildNode, BUILD_SLOT_DRAW_STATE);

		//one node per pool slice, the slices keep their pages from frame to frame
		const RenderGraphNodeExecutionCallback sliceCallbacks[SHADOW_MAX_POOL_SLICES] =
		{
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(0, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(1, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(2, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(3, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(4, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(5, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(6, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<ShadowRasterStage*>(usrData)->executeSlice(7, execContext); }
		};
		static_assert(SHADOW_MAX_POOL_SLICES == 8, "one callback per slice");
		m_sliceNodeCount = m_atlas->getSliceCount();
		for (uint32_t slice = 0; slice < SHADOW_MAX_POOL_SLICES; ++slice)
		{
			m_sliceNodes[slice] = nullptr;
		}
		for (uint32_t slice = 0; slice < m_sliceNodeCount; ++slice)
		{
			RenderGraphNodeSlotDefinition slotdefs[SLICE_SLOT_COUNT] =
			{
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::D32_SFLOAT, RESOURCE_USAGE_DEPTH_STENCIL_TEXTURE,
					ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_FRAGMENT, 1, 1, RenderNodeClearFrequency::NONE, depthClearValue(), RGNS_FLAG_ALWAYS_REQUIRE_LOAD)},
				indirectArgs(SHADERSTAGE_VERTEX),
				indirectArgs(SHADERSTAGE_VERTEX),
				storage(ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX),
				storage(ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX),
				storage(ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX)
			};
			char name[64];
			snprintf(name, sizeof(name), "shadowRasterSlice%uNode", slice);
			RenderNode* node = graph->createRenderNode(countOf(slotdefs), slotdefs, sliceCallbacks[slice], this, name);
			m_sliceNodes[slice] = node;
			graph->createEdge(m_buildNode, BUILD_SLOT_DRAW_ARGS, node, SLICE_SLOT_DRAW_ARGS);
			graph->createEdge(m_buildNode, BUILD_SLOT_DRAW_RECORDS, node, SLICE_SLOT_DRAW_RECORDS);
			graph->createEdge(m_buildNode, BUILD_SLOT_DRAW_STATE, node, SLICE_SLOT_DRAW_STATE);
			graph->markSlotUsedAfterGraph(node, SLICE_SLOT_DEPTH);
		}
	}

	void ShadowRasterStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraph* graph = getGraph();

		RenderGraphResourceId chunksId = m_viewWorkNode->getRenderGraphResourceIdForSlot(VW_SLOT_CHUNKS);
		RenderGraphResourceId drawStateId = m_viewWorkNode->getRenderGraphResourceIdForSlot(VW_SLOT_DRAW_STATE);
		RenderGraphResourceId buildArgsId = m_viewWorkNode->getRenderGraphResourceIdForSlot(VW_SLOT_BUILD_ARGS);
		//read back for the capacities
		graph->markExtraUsageFlagsForResource(chunksId, RESOURCE_USAGE_COPY_SOURCE);
		graph->markExtraUsageFlagsForResource(drawStateId, RESOURCE_USAGE_COPY_SOURCE);

		m_viewRects.onRenderGraphCompiled(graph, m_viewWorkNode->getRenderGraphResourceIdForSlot(VW_SLOT_VIEW_RECTS));
		m_chunks.onRenderGraphCompiled(graph, chunksId);
		m_drawArgs.onRenderGraphCompiled(graph, m_buildNode->getRenderGraphResourceIdForSlot(BUILD_SLOT_DRAW_ARGS));
		m_drawRecords.onRenderGraphCompiled(graph, m_buildNode->getRenderGraphResourceIdForSlot(BUILD_SLOT_DRAW_RECORDS));

		m_buildArgs = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(buildArgsId).resourceUsage, sizeof(DispatchIndirectArguments)), "Realtime Shadow Build Draws Args");
		graph->setRenderGraphResourceBuffer(buildArgsId, m_buildArgs);
		m_drawState = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(drawStateId).resourceUsage, SHADOW_DRAW_STATE_SIZE_IN_BYTES), "Realtime Shadow Draw State");
		graph->setRenderGraphResourceBuffer(drawStateId, m_drawState);

		for (uint32_t slice = 0; slice < m_sliceNodeCount; ++slice)
		{
			graph->setRenderGraphResourceTexture(m_sliceNodes[slice]->getRenderGraphResourceIdForSlot(SLICE_SLOT_DEPTH), m_atlas->getSliceTexture(slice));
		}

		uint64_t signature = m_sliceNodes[0]->getAttachmentSignature();
		if (signature != m_psoRenderPassSignature)
		{
			destroyPsos();
			m_psoRenderPassSignature = signature;
		}
	}

	void ShadowRasterStage::destroyPsos()
	{
		for (GraphicsPipelineStateHandle& pso : m_psos)
		{
			if (pso != YAPT_NULL_HANDLE)
			{
				Gfx::destroyGraphicsPipelineState(getRenderer()->getGfxHandle(), pso);
				pso = YAPT_NULL_HANDLE;
			}
		}
	}

	//the slices' render passes are alike, the psos are made with the first one's. Depth bias is not dynamic: one pso per bias kind,
	//the slope bias pushes the stored depth away from the light (smaller in reversed Z)
	void ShadowRasterStage::recreatePsos()
	{
		destroyPsos();
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderPassHandle renderPass = m_sliceNodes[0]->getRenderPassHandle();
		m_clearPsoDesc.pipelineDesc.renderPass = renderPass;
		m_psos[PSO_CLEAR] = Gfx::createGraphicsPipelineState(gfx, m_clearPsoDesc.pipelineDesc);

		m_psoSlopeBias[SHADOW_VIEW_TYPE_DIRECTIONAL] = m_directionalSlopeBiasVar.get();
		m_psoSlopeBias[SHADOW_VIEW_TYPE_PERSPECTIVE] = m_localSlopeBiasVar.get();
		m_drawPsoDesc.pipelineDesc.renderPass = renderPass;
		for (uint32_t kind = 0; kind < SHADOW_BIAS_KINDS; ++kind)
		{
			m_drawPsoDesc.rasterizerStateDescription.depthBiasEnable = m_psoSlopeBias[kind] != 0.f;
			m_drawPsoDesc.rasterizerStateDescription.depthBiasConstantFactor = 0.f;
			m_drawPsoDesc.rasterizerStateDescription.depthBiasClamp = 0.f;
			m_drawPsoDesc.rasterizerStateDescription.depthBiasSlopeFactor = -m_psoSlopeBias[kind];
			m_psos[PSO_DIRECTIONAL + kind] = Gfx::createGraphicsPipelineState(gfx, m_drawPsoDesc.pipelineDesc);
		}
	}

	void ShadowRasterStage::shutdown()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		destroyPsos();
		m_viewWorkPass.deinit();
		m_cullPass.deinit();
		m_buildPass.deinit();
		if (m_clearDescSet != YAPT_NULL_HANDLE)
		{
			m_clearLayout.getDescriptorSetUtility(0).freeDescriptorSet(m_clearDescSet);
			m_clearDescSet = YAPT_NULL_HANDLE;
		}
		if (m_drawDescSet != YAPT_NULL_HANDLE)
		{
			m_drawLayout.getDescriptorSetUtility(0).freeDescriptorSet(m_drawDescSet);
			m_drawDescSet = YAPT_NULL_HANDLE;
		}
		m_viewRects.release();
		m_chunks.release();
		m_drawArgs.release();
		m_drawRecords.release();
		for (NeededReadback& readback : m_neededReadbacks)
		{
			if (readback.fence != InvalidFenceHandle)
			{
				Gfx::freeFence(gfx, readback.fence);
			}
			Gfx::destroyBuffer(gfx, readback.buffer);
		}
		m_neededReadbacks.clear();
	}

	JobHandle ShadowRasterStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ShadowRasterStage::update(const UpdateData& data)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderGraph* graph = getGraph();

		if (m_psos[PSO_CLEAR] == YAPT_NULL_HANDLE || m_psoSlopeBias[SHADOW_VIEW_TYPE_DIRECTIONAL] != m_directionalSlopeBiasVar.get() || m_psoSlopeBias[SHADOW_VIEW_TYPE_PERSPECTIVE] != m_localSlopeBiasVar.get())
		{
			recreatePsos();
		}

		uint32_t viewCount = m_shadowViews->getViewCount();
		m_viewRects.ensureCapacity(glm::max(viewCount, 1u));
		m_chunks.ensureCapacity(m_chunkCapacity);
		m_drawArgs.ensureCapacity(SHADOW_DRAW_REGIONS * m_regionCapacity);
		m_drawRecords.ensureCapacity(SHADOW_DRAW_REGIONS * m_regionCapacity);

		m_cullPushConstants.viewCount = viewCount;
		m_cullPushConstants.instanceCount = m_sceneResources->getInstanceCount();
		m_cullPushConstants.chunkCapacity = m_chunkCapacity;
		m_cullPushConstants.regionCapacity = m_regionCapacity;
		m_drawPushConstants.constantBias = m_constantBiasVar.get();

		const SceneInstanceData& instanceData = m_sceneResources->getInstanceData();
		BufferViewHandle transforms = instanceData.getTransformsBufferView();
		BufferViewHandle matMeshIndices = instanceData.getMaterialAndMeshIndicesBufferView();
		BufferViewHandle instanceFlags = instanceData.getFlagsBufferView();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewHandle meshlets = m_sceneResources->getMeshManager()->getMeshletBufferViewHandle();
		BufferViewHandle views = ShadowPoseStage::getViewsView(gfx, graph->getBufferFromNodeSlot(m_viewWorkNode->getSortedIndex(), VW_SLOT_SHADOW_VIEWS));

		size_t viewWorkIndex = m_viewWorkNode->getSortedIndex();
		size_t buildIndex = m_buildNode->getSortedIndex();
		BufferViewHandle renderList = getRawView(gfx, graph->getBufferFromNodeSlot(viewWorkIndex, VW_SLOT_RENDER_LIST));
		BufferViewHandle renderMasks = getRawView(gfx, graph->getBufferFromNodeSlot(viewWorkIndex, VW_SLOT_RENDER_MASKS));
		BufferViewHandle headers = getRawView(gfx, graph->getBufferFromNodeSlot(buildIndex, BUILD_SLOT_HEADERS));
		BufferViewHandle tables = getRawView(gfx, graph->getBufferFromNodeSlot(buildIndex, BUILD_SLOT_TABLES));
		BufferViewHandle viewRects = getRawView(gfx, m_viewRects.getBuffer());
		BufferViewHandle chunks = getRawView(gfx, m_chunks.getBuffer());
		BufferViewHandle buildArgs = getRawView(gfx, m_buildArgs);
		BufferViewHandle drawArgs = getRawView(gfx, m_drawArgs.getBuffer());
		BufferViewHandle drawRecords = getRawView(gfx, m_drawRecords.getBuffer());
		BufferViewHandle drawState = getRawView(gfx, m_drawState);
		{
			DescriptorSetUpdate updates[] = {
				{28, 0, 1, DescriptorPtr(&views)},
				{37, 0, 1, DescriptorPtr(&renderList)},
				{40, 0, 1, DescriptorPtr(&renderMasks)},
				{41, 0, 1, DescriptorPtr(&viewRects)},
				{43, 0, 1, DescriptorPtr(&chunks)},
				{45, 0, 1, DescriptorPtr(&buildArgs)},
				{48, 0, 1, DescriptorPtr(&drawState)}
			};
			m_viewWorkPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = {
				{3, 0, 1, DescriptorPtr(&transforms)},
				{4, 0, 1, DescriptorPtr(&matMeshIndices)},
				{7, 0, 1, DescriptorPtr(&meshEntries)},
				{28, 0, 1, DescriptorPtr(&views)},
				{30, 0, 1, DescriptorPtr(&instanceFlags)},
				{42, 0, 1, DescriptorPtr(&viewRects)},
				{43, 0, 1, DescriptorPtr(&chunks)},
				{45, 0, 1, DescriptorPtr(&buildArgs)}
			};
			m_cullPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = {
				{3, 0, 1, DescriptorPtr(&transforms)},
				{8, 0, 1, DescriptorPtr(&meshlets)},
				{28, 0, 1, DescriptorPtr(&views)},
				{32, 0, 1, DescriptorPtr(&headers)},
				{33, 0, 1, DescriptorPtr(&tables)},
				{40, 0, 1, DescriptorPtr(&renderMasks)},
				{42, 0, 1, DescriptorPtr(&viewRects)},
				{44, 0, 1, DescriptorPtr(&chunks)},
				{46, 0, 1, DescriptorPtr(&drawArgs)},
				{47, 0, 1, DescriptorPtr(&drawRecords)},
				{48, 0, 1, DescriptorPtr(&drawState)}
			};
			m_buildPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}

		{
			DescriptorSetUtility& descSets = m_clearLayout.getDescriptorSetUtility(0);
			if (m_clearDescSet != YAPT_NULL_HANDLE)
			{
				descSets.freeDescriptorSet(m_clearDescSet);
			}
			m_clearDescSet = descSets.getNewDescriptorSet();
			DescriptorSetUpdate updates[] = { {37, 0, 1, DescriptorPtr(&renderList)} };
			Gfx::updateDescriptorSet(gfx, m_clearDescSet, updates, countOf(updates));
		}
		{
			DescriptorSetUtility& descSets = m_drawLayout.getDescriptorSetUtility(0);
			if (m_drawDescSet != YAPT_NULL_HANDLE)
			{
				descSets.freeDescriptorSet(m_drawDescSet);
			}
			m_drawDescSet = descSets.getNewDescriptorSet();
			DescriptorSetUpdate updates[] = {
				{3, 0, 1, DescriptorPtr(&transforms)},
				{4, 0, 1, DescriptorPtr(&matMeshIndices)},
				{7, 0, 1, DescriptorPtr(&meshEntries)},
				{28, 0, 1, DescriptorPtr(&views)},
				{39, 0, 1, DescriptorPtr(&drawRecords)}
			};
			Gfx::updateDescriptorSet(gfx, m_drawDescSet, updates, countOf(updates));
		}
		return {};
	}

	void ShadowRasterStage::executeViewWork(const RenderGraphNodeExecutionContext& execContext)
	{
		m_viewWorkPass.bindForDispatch(execContext.cmdBuffer);
		m_viewWorkPass.pushConstants(execContext.cmdBuffer, &m_cullPushConstants, sizeof(m_cullPushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, glm::max(m_cullPushConstants.viewCount, 1u), 1, 1);
	}

	void ShadowRasterStage::executeCull(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_cullPushConstants.viewCount == 0 || m_cullPushConstants.instanceCount == 0)
		{
			return;
		}
		uint32_t groups = glm::min((m_cullPushConstants.instanceCount + CULL_THREADGROUP_SIZE - 1) / CULL_THREADGROUP_SIZE, (uint32_t)CULL_MAX_DISPATCH_GROUPS);
		m_cullPass.bindForDispatch(execContext.cmdBuffer);
		m_cullPass.pushConstants(execContext.cmdBuffer, &m_cullPushConstants, sizeof(m_cullPushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, groups, glm::min(m_cullPushConstants.viewCount, (uint32_t)CULL_MAX_DISPATCH_GROUPS), 1);
	}

	void ShadowRasterStage::executeBuild(const RenderGraphNodeExecutionContext& execContext)
	{
		m_buildPass.bindForDispatch(execContext.cmdBuffer);
		m_buildPass.pushConstants(execContext.cmdBuffer, &m_cullPushConstants, sizeof(m_cullPushConstants));
		m_buildPass.dispatchIndirect(execContext.cmdBuffer, m_buildArgs, 0);
	}

	void ShadowRasterStage::executeSlice(uint32_t slice, const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_psos[PSO_CLEAR] == YAPT_NULL_HANDLE)
		{
			return;
		}
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		CommandBufferHandle cmd = execContext.cmdBuffer;
		DrawPushConstants pushConstants = m_drawPushConstants;
		pushConstants.slice = slice;

		Gfx::setGraphicsPipelineState(gfx, cmd, m_psos[PSO_CLEAR]);
		setViewportAndScissor(gfx, cmd, SHADOW_POOL_SLICE_SIZE, SHADOW_POOL_SLICE_SIZE);
		Gfx::bindDescriptorSets(gfx, cmd, BindingPoint::BINDING_POINT_GRAPHICS, m_clearLayout.getPipelineLayoutHandle(), &m_clearDescSet, 0, 1, nullptr, 0);
		Gfx::pushConstants(gfx, cmd, BindingPoint::BINDING_POINT_GRAPHICS, m_clearLayout.getPipelineLayoutHandle(), 0, sizeof(pushConstants), &pushConstants);
		Gfx::drawIndirect(gfx, cmd, m_drawState, SHADOW_DRAW_STATE_CLEAR_ARGS_OFFSET, 1);

		DescriptorSetHandle bindings[] = {
			m_drawDescSet,
			getRenderer()->getTextureManager()->getTextureArrayDescSet(),
			getRenderer()->getBufferManager()->getBufferArrayDescSet()
		};
		for (uint32_t kind = 0; kind < SHADOW_BIAS_KINDS; ++kind)
		{
			uint32_t region = slice * SHADOW_BIAS_KINDS + kind;
			Gfx::setGraphicsPipelineState(gfx, cmd, m_psos[PSO_DIRECTIONAL + kind]);
			setViewportAndScissor(gfx, cmd, SHADOW_POOL_SLICE_SIZE, SHADOW_POOL_SLICE_SIZE);
			Gfx::bindDescriptorSets(gfx, cmd, BindingPoint::BINDING_POINT_GRAPHICS, m_drawLayout.getPipelineLayoutHandle(), bindings, 0, countOf(bindings), nullptr, 0);
			Gfx::pushConstants(gfx, cmd, BindingPoint::BINDING_POINT_GRAPHICS, m_drawLayout.getPipelineLayoutHandle(), 0, sizeof(pushConstants), &pushConstants);
			Gfx::drawIndirect(gfx, cmd, m_drawArgs.getBuffer(), size_t(region) * m_regionCapacity * sizeof(DrawIndirectArguments), m_regionCapacity, sizeof(DrawIndirectArguments), m_drawState, region * sizeof(uint32_t));
		}
	}

	void ShadowRasterStage::afterSubmit()
	{
		readBackNeeded();
	}

	void ShadowRasterStage::growToNeeded(const uint32_t* needed)
	{
		bool overflowed = false;
		uint32_t regionNeeded = 0;
		for (uint32_t region = 0; region < SHADOW_DRAW_REGIONS; ++region)
		{
			regionNeeded = glm::max(regionNeeded, needed[region]);
		}
		if (regionNeeded > m_regionCapacity)
		{
			uint32_t capacity = growCapacity(regionNeeded);
			YAPT_LOG_WARNING("Realtime shadows: a pool slice needed %u page draws but only %u fit, growing to %u", regionNeeded, m_regionCapacity, capacity);
			m_regionCapacity = capacity;
			overflowed = true;
		}
		uint32_t chunksNeeded = needed[SHADOW_DRAW_REGIONS + 1];
		if (chunksNeeded > m_chunkCapacity)
		{
			uint32_t capacity = growCapacity(chunksNeeded);
			YAPT_LOG_WARNING("Realtime shadows: the casters needed %u meshlet chunks but only %u fit, growing to %u", chunksNeeded, m_chunkCapacity, capacity);
			m_chunkCapacity = capacity;
			overflowed = true;
		}
		//pages rendered while draws were dropped miss casters and nothing renders them again: start over
		if (overflowed)
		{
			m_shadowViews->invalidateAll();
		}
	}

	//the draws each region needed and the caster chunks needed, a few frames old. Every frame is read back: the pages are rendered
	//once, an overflow in a skipped frame would go unnoticed
	void ShadowRasterStage::readBackNeeded()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		for (NeededReadback& readback : m_neededReadbacks)
		{
			if (readback.fence == InvalidFenceHandle || Gfx::getFenceState(gfx, readback.fence) != FenceState::Signaled)
			{
				continue;
			}
			Gfx::freeFence(gfx, readback.fence);
			readback.fence = InvalidFenceHandle;

			uint32_t needed[NEEDED_READBACK_SIZE / sizeof(uint32_t)];
			memcpy(needed, Gfx::map(gfx, readback.buffer, 0, NEEDED_READBACK_SIZE), NEEDED_READBACK_SIZE);
			Gfx::unmap(gfx, readback.buffer, 0, 0);
			growToNeeded(needed);
		}

		NeededReadback& next = m_neededReadbacks[m_nextNeededReadback];
		assert(next.fence == InvalidFenceHandle && "its frame can no longer be in flight");
		m_nextNeededReadback = (m_nextNeededReadback + 1) % m_neededReadbacks.size();

		BufferReadbackDefinition copies[2];
		copies[0].src = m_drawState;
		copies[0].dst = next.buffer;
		copies[0].def = { 0, 0, SHADOW_DRAW_STATE_CLEAR_ARGS_OFFSET };
		copies[1].src = m_chunks.getBuffer();
		copies[1].dst = next.buffer;
		copies[1].def = { 0, SHADOW_DRAW_STATE_CLEAR_ARGS_OFFSET, SHADOW_CASTER_CHUNK_HEADER_SIZE_IN_BYTES };

		ReadbackDefinitions defs = {};
		defs.bufferReadbackDefinitions = copies;
		defs.bufferReadbackCount = (uint32_t)countOf(copies);

		next.fence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
		Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, next.fence);
	}

	RenderStageConnection ShadowRasterStage::getOutputConnection(size_t id)
	{
		assert(id >= SHADOWRASTER_STAGE_CONNECTION_SLICE_0 && id < SHADOWRASTER_STAGE_CONNECTION_SLICE_0 + m_sliceNodeCount && "Stage connection id not recognized");
		return { m_sliceNodes[id - SHADOWRASTER_STAGE_CONNECTION_SLICE_0], SLICE_SLOT_DEPTH };
	}

	void ShadowRasterStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		RenderGraph* graph = getGraph();
		switch (id)
		{
		case SHADOWRASTER_STAGE_CONNECTION_TILE_HEADERS:
			graph->createEdge(connection.node, connection.slot, m_buildNode, BUILD_SLOT_HEADERS);
			break;
		case SHADOWRASTER_STAGE_CONNECTION_PAGE_TABLES:
			graph->createEdge(connection.node, connection.slot, m_buildNode, BUILD_SLOT_TABLES);
			break;
		case SHADOWRASTER_STAGE_CONNECTION_RENDER_LIST:
			graph->createEdge(connection.node, connection.slot, m_viewWorkNode, VW_SLOT_RENDER_LIST);
			for (uint32_t slice = 0; slice < m_sliceNodeCount; ++slice)
			{
				graph->createEdge(connection.node, connection.slot, m_sliceNodes[slice], SLICE_SLOT_RENDER_LIST);
			}
			break;
		case SHADOWRASTER_STAGE_CONNECTION_SHADOW_VIEWS:
			graph->createEdge(connection.node, connection.slot, m_viewWorkNode, VW_SLOT_SHADOW_VIEWS);
			graph->createEdge(connection.node, connection.slot, m_cullNode, CULL_SLOT_SHADOW_VIEWS);
			graph->createEdge(connection.node, connection.slot, m_buildNode, BUILD_SLOT_SHADOW_VIEWS);
			for (uint32_t slice = 0; slice < m_sliceNodeCount; ++slice)
			{
				graph->createEdge(connection.node, connection.slot, m_sliceNodes[slice], SLICE_SLOT_SHADOW_VIEWS);
			}
			break;
		case SHADOWRASTER_STAGE_CONNECTION_TILE_RENDER_MASKS:
			graph->createEdge(connection.node, connection.slot, m_viewWorkNode, VW_SLOT_RENDER_MASKS);
			graph->createEdge(connection.node, connection.slot, m_buildNode, BUILD_SLOT_RENDER_MASKS);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
