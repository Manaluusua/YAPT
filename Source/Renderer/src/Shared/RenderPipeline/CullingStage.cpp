#include <Renderer/Shared/RenderPipeline/CullingStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Math/MathUtility.h>
#include <Common/Logger.h>
#include <stdio.h>
#include <string.h>

namespace YAPT
{
	namespace
	{
		enum ResetSlots
		{
			RESET_SLOT_VISIBLE_LIST,
			RESET_SLOT_VISIBLE_ARGS,
			RESET_SLOT_BOUNDS,
			RESET_SLOT_OCCLUDED_LIST,
			RESET_SLOT_OCCLUDED_ARGS,
			RESET_SLOT_VISIBLE_LIST2,
			RESET_SLOT_VISIBLE_ARGS2,
			RESET_SLOT_COUNT_OCCLUSION
		};

		//optional slots follow, see Phase1Slots
		enum Phase1FixedSlots
		{
			PHASE1_SLOT_ENTRIES,
			PHASE1_SLOT_VISIBLE_LIST,
			PHASE1_SLOT_VISIBLE_ARGS,
			PHASE1_SLOT_BOUNDS,
			PHASE1_FIXED_SLOT_COUNT
		};

		enum Phase2Slots
		{
			PHASE2_SLOT_ENTRIES,
			PHASE2_SLOT_VISIBLE_LIST,
			PHASE2_SLOT_VISIBLE_ARGS,
			PHASE2_SLOT_BOUNDS,
			PHASE2_SLOT_PYRAMID,
			PHASE2_SLOT_OCCLUDED_LIST,
			PHASE2_SLOT_OCCLUDED_ARGS
		};

		enum BuildPyramidSlots
		{
			PYRAMID_SLOT_DEPTH,
			PYRAMID_SLOT_PYRAMID,
			PYRAMID_SLOT_COUNTER
		};

		const size_t NO_SLOT = size_t(-1);
		const uint32_t MIN_LIST_CAPACITY = 1024;
		const uint64_t STATS_INTERVAL_IN_FRAMES = 60;
		//visible list header, bounds, entry count, phase 2 visible list header, occluded list header
		const size_t STATS_VISIBLE_OFFSET = 0;
		const size_t STATS_BOUNDS_OFFSET = STATS_VISIBLE_OFFSET + CULL_LIST_HEADER_SIZE_IN_BYTES;
		const size_t STATS_ENTRY_COUNT_OFFSET = STATS_BOUNDS_OFFSET + CULL_BOUNDS_SIZE_IN_BYTES;
		const size_t STATS_VISIBLE2_OFFSET = STATS_ENTRY_COUNT_OFFSET + CULL_ENTRY_COUNT_SIZE_IN_BYTES;
		const size_t STATS_OCCLUDED_OFFSET = STATS_VISIBLE2_OFFSET + CULL_LIST_HEADER_SIZE_IN_BYTES;
		const size_t STATS_SIZE = STATS_OCCLUDED_OFFSET + CULL_LIST_HEADER_SIZE_IN_BYTES;

		float orderedUintToFloat(uint32_t u)
		{
			uint32_t bits = (u & 0x80000000u) != 0 ? (u & 0x7FFFFFFFu) : ~u;
			float f;
			memcpy(&f, &bits, sizeof(float));
			return f;
		}

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}

		RenderGraphBufferSlotDefinition storage(AccessFlags access)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, access, SHADERSTAGE_COMPUTE);
		}

		RenderGraphBufferSlotDefinition indirectArgs()
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE);
		}
	}

	CullingStage::CullingStage(const CullingStageDesc& desc)
		:m_boundsMask(desc.boundsMask),
		m_gpuEntryCount(desc.gpuEntryCount),
		m_occlusion(desc.occlusion),
		m_externalPyramidSource(desc.externalPyramidSource),
		m_resetNode(nullptr),
		m_phase1Node(nullptr),
		m_phase2Node(nullptr),
		m_buildPyramidNodes{ nullptr, nullptr },
		m_phase1Slots{ NO_SLOT, NO_SLOT, NO_SLOT, NO_SLOT, NO_SLOT },
		m_visibleArgs(YAPT_NULL_HANDLE),
		m_visibleArgs2(YAPT_NULL_HANDLE),
		m_occludedArgs(YAPT_NULL_HANDLE),
		m_bounds(YAPT_NULL_HANDLE),
		m_entryCount(0),
		m_mainView{},
		m_frustumEnabled(true),
		m_occlusionEnabled(true),
		m_historyValid(false),
		m_viewFrozen(false),
		m_skipPyramidBuilds(false),
		m_pyramid(YAPT_NULL_HANDLE),
		m_pyramidCounter(YAPT_NULL_HANDLE),
		m_pyramidMipCount(1),
		m_depthSize(1, 1),
		m_statsReadback(YAPT_NULL_HANDLE),
		m_statsFence(InvalidFenceHandle),
		m_lastStatsFrame(0)
	{
		snprintf(m_name, sizeof(m_name), "%s", desc.name != nullptr ? desc.name : "Culling");
		assert(!(m_occlusion && m_externalPyramidSource != nullptr));
	}

	CullingStage::~CullingStage()
	{

	}

	void CullingStage::initialize(const InitializeData& data)
	{
		CRendererConfiguration& config = getRenderer()->getConcreteRendererConfiguration();
		m_freezeVar = config.getOptionsVariable(RVARNAME_CULLING_FREEZE);
		m_logStatsVar = config.getOptionsVariable(RVARNAME_CULLING_LOG_STATS);

		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		const char* phase1Pipeline = m_gpuEntryCount ? (m_occlusion ? "cullPhase1GpuEntryCountOcclusion" : "cullPhase1GpuEntryCount") : (m_occlusion ? "cullPhase1Occlusion" : "cullPhase1");
		if (m_externalPyramidSource != nullptr)
		{
			phase1Pipeline = m_gpuEntryCount ? "cullPhase1GpuEntryCountExternalPyramid" : "cullPhase1ExternalPyramid";
		}
		m_resetPass.init(getRenderer(), shaders->getShaderPipeline(m_occlusion ? "cullResetOcclusion" : "cullReset"));
		m_resetPass.createPipelineState();
		m_phase1Pass.init(getRenderer(), shaders->getShaderPipeline(phase1Pipeline));
		m_phase1Pass.createPipelineState();

		char name[96];
		snprintf(name, sizeof(name), "%s Constants", m_name);
		m_constants.init(data.pipelineLifetimeResources, name);
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		snprintf(name, sizeof(name), "%s Visible List", m_name);
		m_visibleList.init(gfx, name, CULL_LIST_HEADER_SIZE_IN_BYTES, sizeof(uint32_t), MIN_LIST_CAPACITY);

		if (m_occlusion)
		{
			m_phase2Pass.init(getRenderer(), shaders->getShaderPipeline("cullPhase2"));
			m_phase2Pass.createPipelineState();
			snprintf(name, sizeof(name), "%s Visible List Phase 2", m_name);
			m_visibleList2.init(gfx, name, CULL_LIST_HEADER_SIZE_IN_BYTES, sizeof(uint32_t), MIN_LIST_CAPACITY);
			snprintf(name, sizeof(name), "%s Occluded List", m_name);
			m_occludedList.init(gfx, name, CULL_LIST_HEADER_SIZE_IN_BYTES, sizeof(uint32_t), MIN_LIST_CAPACITY);

			m_renderResolutionVar = config.getIntVariable(RVARNAME_RENDER_RESOLUTION);
			m_pyramidBuilders[0].init(getRenderer(), data.pipelineLifetimeResources, DepthPyramidBuilder::Type::FARTHEST);
			m_pyramidBuilders[1].init(getRenderer(), data.pipelineLifetimeResources, DepthPyramidBuilder::Type::FARTHEST);

			//the builds count finished groups in it and leave it at zero
			snprintf(name, sizeof(name), "%s Depth Pyramid Counter", m_name);
			m_pyramidCounter = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_STORAGE_BUFFER | RESOURCE_USAGE_COPY_DESTINATION, CULL_ENTRY_COUNT_SIZE_IN_BYTES),
				{ RESOURCE_USAGE_COPY_DESTINATION, ACCESS_FLAGS_WRITE, SHADERSTAGE_NONE }, name);
			const uint32_t zeros[CULL_ENTRY_COUNT_SIZE_IN_BYTES / sizeof(uint32_t)] = {};
			Gfx::uploadBuffer(gfx, m_pyramidCounter, 0, sizeof(zeros), zeros, GpuUploadStage::DURING_RENDER);
		}

		m_mainView.includeMask = ~0u;
		m_mainView.flags = CULL_VIEW_FLAG_FRUSTUM;
		for (vec4p& plane : m_mainView.planes)
		{
			plane = vec4p(0.f, 0.f, 0.f, 1.f);
		}
	}

	void CullingStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		if (m_occlusion)
		{
			//the slots declare the mip count, a resolution that changes it recompiles the graph (needsRecompile)
			m_pyramidMipCount = DepthPyramidBuilder::getMipCount(getRenderResolution());
		}
		else if (m_externalPyramidSource != nullptr)
		{
			//its nodes are created first, it is added to the pipeline before this stage
			m_pyramidMipCount = m_externalPyramidSource->getDepthPyramidMipCount();
		}
		const RenderGraphTextureSlotDefinition sampledPyramid(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, m_pyramidMipCount, 1);

		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE),
				storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE) };
			m_resetNode = graph->createComputeNode(m_occlusion ? RESET_SLOT_COUNT_OCCLUSION : RESET_SLOT_OCCLUDED_LIST, slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<CullingStage*>(usrData)->executeReset(execContext);
				},
				this, "cullResetNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[PHASE1_FIXED_SLOT_COUNT + 5] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE) };
			size_t slotCount = PHASE1_FIXED_SLOT_COUNT;
			m_phase1Slots = { NO_SLOT, NO_SLOT, NO_SLOT, NO_SLOT, NO_SLOT };
			if (m_gpuEntryCount)
			{
				m_phase1Slots.entryCount = slotCount;
				slotdefs[slotCount++] = storage(ACCESS_FLAGS_READ);
				m_phase1Slots.entryArgs = slotCount;
				slotdefs[slotCount++] = indirectArgs();
			}
			if (m_occlusion || m_externalPyramidSource != nullptr)
			{
				m_phase1Slots.pyramid = slotCount;
				slotdefs[slotCount++] = sampledPyramid;
			}
			if (m_occlusion)
			{
				m_phase1Slots.occluded = slotCount;
				slotdefs[slotCount++] = storage(ACCESS_FLAGS_READ_WRITE);
				m_phase1Slots.occludedArgs = slotCount;
				slotdefs[slotCount++] = storage(ACCESS_FLAGS_READ_WRITE);
			}
			m_phase1Node = graph->createComputeNode(slotCount, slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<CullingStage*>(usrData)->executePhase1(execContext);
				},
				this, "cullPhase1Node");
		}

		graph->createEdge(m_resetNode, RESET_SLOT_VISIBLE_LIST, m_phase1Node, PHASE1_SLOT_VISIBLE_LIST);
		graph->createEdge(m_resetNode, RESET_SLOT_VISIBLE_ARGS, m_phase1Node, PHASE1_SLOT_VISIBLE_ARGS);
		graph->createEdge(m_resetNode, RESET_SLOT_BOUNDS, m_phase1Node, PHASE1_SLOT_BOUNDS);
		//read back for the stats
		graph->markSlotUsedAfterGraph(m_phase1Node, PHASE1_SLOT_VISIBLE_LIST);

		if (!m_occlusion)
		{
			graph->markSlotUsedAfterGraph(m_phase1Node, PHASE1_SLOT_BOUNDS);
			return;
		}

		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE),
				sampledPyramid, storage(ACCESS_FLAGS_READ), indirectArgs() };
			m_phase2Node = graph->createComputeNode(countOf(slotdefs), slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<CullingStage*>(usrData)->executePhase2(execContext);
				},
				this, "cullPhase2Node");
		}
		for (size_t i = 0; i < 2; ++i)
		{
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE, m_pyramidMipCount, 1)},
				storage(ACCESS_FLAGS_READ_WRITE)
			};
			const RenderGraphNodeExecutionCallback callbacks[] =
			{
				[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<CullingStage*>(usrData)->executeBuildPyramid(0, execContext); },
				[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<CullingStage*>(usrData)->executeBuildPyramid(1, execContext); }
			};
			RenderGraphNodeExecutionCallback callback = callbacks[i];
			m_buildPyramidNodes[i] = graph->createComputeNode(countOf(slotdefs), slotdefs, callback, this, i == 0 ? "buildDepthPyramidAfterPhase1Node" : "buildDepthPyramidFinalNode");
		}

		graph->createEdge(m_resetNode, RESET_SLOT_OCCLUDED_LIST, m_phase1Node, m_phase1Slots.occluded);
		graph->createEdge(m_resetNode, RESET_SLOT_OCCLUDED_ARGS, m_phase1Node, m_phase1Slots.occludedArgs);
		graph->createEdge(m_resetNode, RESET_SLOT_VISIBLE_LIST2, m_phase2Node, PHASE2_SLOT_VISIBLE_LIST);
		graph->createEdge(m_resetNode, RESET_SLOT_VISIBLE_ARGS2, m_phase2Node, PHASE2_SLOT_VISIBLE_ARGS);
		graph->createEdge(m_phase1Node, PHASE1_SLOT_BOUNDS, m_phase2Node, PHASE2_SLOT_BOUNDS);
		graph->createEdge(m_phase1Node, m_phase1Slots.occluded, m_phase2Node, PHASE2_SLOT_OCCLUDED_LIST);
		graph->createEdge(m_phase1Node, m_phase1Slots.occludedArgs, m_phase2Node, PHASE2_SLOT_OCCLUDED_ARGS);
		//the pyramid: the previous frame's read by phase 1, rebuilt, read by phase 2, rebuilt for the next frame
		graph->createEdge(m_phase1Node, m_phase1Slots.pyramid, m_buildPyramidNodes[0], PYRAMID_SLOT_PYRAMID);
		graph->createEdge(m_buildPyramidNodes[0], PYRAMID_SLOT_PYRAMID, m_phase2Node, PHASE2_SLOT_PYRAMID);
		graph->createEdge(m_phase2Node, PHASE2_SLOT_PYRAMID, m_buildPyramidNodes[1], PYRAMID_SLOT_PYRAMID);
		graph->createEdge(m_buildPyramidNodes[0], PYRAMID_SLOT_COUNTER, m_buildPyramidNodes[1], PYRAMID_SLOT_COUNTER);

		graph->markSlotUsedAfterGraph(m_phase2Node, PHASE2_SLOT_BOUNDS);
		graph->markSlotUsedAfterGraph(m_phase2Node, PHASE2_SLOT_VISIBLE_LIST);
		graph->markSlotUsedAfterGraph(m_phase2Node, PHASE2_SLOT_OCCLUDED_LIST);
		//read by the next frame's phase 1
		graph->markSlotUsedAfterGraph(m_buildPyramidNodes[1], PYRAMID_SLOT_PYRAMID);
	}

	bool CullingStage::needsRecompile()
	{
		if (m_externalPyramidSource != nullptr)
		{
			return m_externalPyramidSource->getDepthPyramidMipCount() != m_pyramidMipCount;
		}
		return m_occlusion && DepthPyramidBuilder::getMipCount(getRenderResolution()) != m_pyramidMipCount;
	}

	uvec2 CullingStage::getRenderResolution()
	{
		ivec2 resolution = m_renderResolutionVar.getVec<ivec2p>();
		return uvec2((uint32_t)max(resolution.x, 1), (uint32_t)max(resolution.y, 1));
	}

	RenderGraphNode* CullingStage::getBoundsNode()
	{
		return m_occlusion ? (RenderGraphNode*)m_phase2Node : (RenderGraphNode*)m_phase1Node;
	}

	uint32_t CullingStage::getDepthPyramidMipCount() const
	{
		return m_pyramidMipCount;
	}

	void CullingStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		if (!m_occlusion)
		{
			return;
		}

		m_depthSize = uvec2(data.newRenderResolutionWidth, data.newRenderResolutionHeight);
		uvec2 pyramidSize = DepthPyramidBuilder::getPyramidSize(m_depthSize);
		if (DepthPyramidBuilder::getMipCount(m_depthSize) != m_pyramidMipCount)
		{
			YAPT_LOG_ERROR("%s: the depth pyramid of a %ux%u view needs %u mips, the graph was compiled for %u", m_name, m_depthSize.x, m_depthSize.y, DepthPyramidBuilder::getMipCount(m_depthSize), m_pyramidMipCount);
		}

		RenderGraphResourceId pyramidId = m_phase1Node->getRenderGraphResourceIdForSlot(m_phase1Slots.pyramid);
		const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(pyramidId);
		char name[96];
		snprintf(name, sizeof(name), "%s Depth Pyramid", m_name);
		TextureDesc pyramidDesc(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, desc.resourceUsage, pyramidSize.x, pyramidSize.y, m_pyramidMipCount, 1);
		TextureHandle pyramid = data.resolutionDependantResourcesPool->requestTexture(pyramidDesc, name);
		if (pyramid != m_pyramid)
		{
			m_historyValid = false;
		}
		m_pyramid = pyramid;
		getGraph()->setRenderGraphResourceTexture(pyramidId, m_pyramid);
	}

	void CullingStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraph* graph = getGraph();
		char name[96];
		auto requestFixedBuffer = [&](RenderGraphNode* node, size_t slot, size_t size, const char* suffix)
		{
			RenderGraphResourceId id = node->getRenderGraphResourceIdForSlot(slot);
			snprintf(name, sizeof(name), "%s %s", m_name, suffix);
			BufferHandle buffer = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(id).resourceUsage, size), name);
			graph->setRenderGraphResourceBuffer(id, buffer);
			return buffer;
		};

		//read back for the stats
		graph->markExtraUsageFlagsForResource(m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_VISIBLE_LIST), RESOURCE_USAGE_COPY_SOURCE);
		graph->markExtraUsageFlagsForResource(m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_BOUNDS), RESOURCE_USAGE_COPY_SOURCE);
		if (m_occlusion)
		{
			graph->markExtraUsageFlagsForResource(m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_VISIBLE_LIST2), RESOURCE_USAGE_COPY_SOURCE);
			graph->markExtraUsageFlagsForResource(m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_OCCLUDED_LIST), RESOURCE_USAGE_COPY_SOURCE);
		}

		m_visibleArgs = requestFixedBuffer(m_resetNode, RESET_SLOT_VISIBLE_ARGS, sizeof(DispatchIndirectArguments), "Visible Args");
		m_bounds = requestFixedBuffer(m_resetNode, RESET_SLOT_BOUNDS, CULL_BOUNDS_SIZE_IN_BYTES, "Bounds");
		m_visibleList.onRenderGraphCompiled(graph, m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_VISIBLE_LIST));

		if (m_occlusion)
		{
			m_visibleArgs2 = requestFixedBuffer(m_resetNode, RESET_SLOT_VISIBLE_ARGS2, sizeof(DispatchIndirectArguments), "Visible Args Phase 2");
			m_occludedArgs = requestFixedBuffer(m_resetNode, RESET_SLOT_OCCLUDED_ARGS, sizeof(DispatchIndirectArguments), "Occluded Args");
			m_visibleList2.onRenderGraphCompiled(graph, m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_VISIBLE_LIST2));
			m_occludedList.onRenderGraphCompiled(graph, m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_OCCLUDED_LIST));
			graph->setRenderGraphResourceBuffer(m_buildPyramidNodes[0]->getRenderGraphResourceIdForSlot(PYRAMID_SLOT_COUNTER), m_pyramidCounter);
			m_historyValid = false;
		}
	}

	void CullingStage::shutdown()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_resetPass.deinit();
		m_phase1Pass.deinit();
		m_phase2Pass.deinit();
		m_pyramidBuilders[0].deinit();
		m_pyramidBuilders[1].deinit();
		if (m_pyramidCounter != YAPT_NULL_HANDLE)
		{
			Gfx::destroyBuffer(gfx, m_pyramidCounter);
			m_pyramidCounter = YAPT_NULL_HANDLE;
		}
		m_visibleList.release();
		m_visibleList2.release();
		m_occludedList.release();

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

	void CullingStage::setEntryCount(uint32_t entryCount)
	{
		m_entryCount = entryCount;
	}

	void CullingStage::setMainView(const mat4& viewProjEngine, const mat4& viewProjRaster, uint32_t includeMask)
	{
		//latched here so the view and the pyramid builds update() skips always agree on the frame that was frozen
		m_viewFrozen = m_freezeVar.get() != 0;
		if (m_viewFrozen)
		{
			return;
		}

		vec4p* p = m_mainView.planes;
		MathUtils::extractFrustumPlanes(viewProjEngine, p[0], p[1], p[2], p[3], p[4], p[5]);
		m_mainView.prevWorldToClip = m_mainView.worldToClip;
		m_mainView.worldToClip = viewProjRaster;
		m_mainView.includeMask = includeMask;
	}

	void CullingStage::setFrustumCullingEnabled(bool enabled)
	{
		m_frustumEnabled = enabled;
	}

	void CullingStage::setOcclusionEnabled(bool enabled)
	{
		m_occlusionEnabled = enabled;
	}

	void CullingStage::invalidateHistory()
	{
		m_historyValid = false;
	}

	JobHandle CullingStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle CullingStage::update(const UpdateData& data)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderGraph* graph = getGraph();

		m_visibleList.ensureCapacity(m_entryCount);
		uint32_t listCapacity = m_visibleList.getCapacity();
		if (m_occlusion)
		{
			m_visibleList2.ensureCapacity(m_entryCount);
			m_occludedList.ensureCapacity(m_entryCount);
			listCapacity = min(listCapacity, min(m_visibleList2.getCapacity(), m_occludedList.getCapacity()));
		}

		//frozen, the pyramid keeps the depth of the last frame before the freeze, which was rendered with the frozen view:
		//both builds are skipped (the camera's depth no longer matches the frozen view) and phase 1 tests the frozen view
		//against it with its own worldToClip. Phase 2 retests against the same pyramid and finds nothing new. After
		//unfreezing, the frozen view becomes the previous view, which matches the pyramid again.
		//Without a valid pyramid (e.g. resized while frozen) the frozen view is only frustum culled and the pyramid is
		//built from the camera's depth so the debug views show something, it is valid again from the first frame unfrozen
		bool frozen = m_viewFrozen;
		m_skipPyramidBuilds = m_occlusion && frozen && m_historyValid;
		bool testOcclusion = (m_occlusion && m_historyValid || m_externalPyramidSource != nullptr) && m_occlusionEnabled;
		if (!frozen)
		{
			m_historyValid = m_occlusion;
		}

		CullConstants* constants = m_constants.getData();
		constants->view = m_mainView;
		if (frozen)
		{
			constants->view.prevWorldToClip = m_mainView.worldToClip;
		}
		constants->view.flags = (m_frustumEnabled ? CULL_VIEW_FLAG_FRUSTUM : 0) | (testOcclusion ? CULL_VIEW_FLAG_OCCLUSION : 0);
		constants->entryCount = m_entryCount;
		constants->boundsMask = m_boundsMask;
		constants->listCapacity = listCapacity;
		m_constants.flush();

		BufferViewHandle listView = getRawView(gfx, m_visibleList.getBuffer());
		BufferViewHandle argsView = getRawView(gfx, m_visibleArgs);
		BufferViewHandle boundsView = getRawView(gfx, m_bounds);
		BufferViewHandle list2View = m_occlusion ? getRawView(gfx, m_visibleList2.getBuffer()) : YAPT_NULL_HANDLE;
		BufferViewHandle args2View = m_occlusion ? getRawView(gfx, m_visibleArgs2) : YAPT_NULL_HANDLE;
		BufferViewHandle occludedView = m_occlusion ? getRawView(gfx, m_occludedList.getBuffer()) : YAPT_NULL_HANDLE;
		BufferViewHandle occludedArgsView = m_occlusion ? getRawView(gfx, m_occludedArgs) : YAPT_NULL_HANDLE;
		BufferViewDesc entriesDesc;
		entriesDesc.structureStrideInBytes = CULL_ENTRY_SIZE_IN_BYTES;
		BufferViewHandle entriesView = Gfx::getBufferView(gfx, graph->getBufferFromNodeSlot(m_phase1Node->getSortedIndex(), PHASE1_SLOT_ENTRIES), entriesDesc);
		{
			DescriptorSetUpdate updates[] = {
				{2, 0, 1, DescriptorPtr(&listView)},
				{3, 0, 1, DescriptorPtr(&argsView)},
				{4, 0, 1, DescriptorPtr(&boundsView)},
				{7, 0, 1, DescriptorPtr(&occludedView)},
				{8, 0, 1, DescriptorPtr(&occludedArgsView)},
				{10, 0, 1, DescriptorPtr(&list2View)},
				{11, 0, 1, DescriptorPtr(&args2View)}
			};
			m_resetPass.reserveAndUpdateDescriptorSet(0, updates, m_occlusion ? countOf(updates) : 3);
		}
		{
			size_t nodeIndex = m_phase1Node->getSortedIndex();
			DescriptorSetUpdate updates[9] = {
				{0, 0, 1, DescriptorPtr(m_constants.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&entriesView)},
				{2, 0, 1, DescriptorPtr(&listView)},
				{3, 0, 1, DescriptorPtr(&argsView)},
				{4, 0, 1, DescriptorPtr(&boundsView)}
			};
			size_t updateCount = 5;
			BufferViewHandle entryCountView = YAPT_NULL_HANDLE;
			TextureViewHandle pyramidView = YAPT_NULL_HANDLE;
			if (m_gpuEntryCount)
			{
				entryCountView = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, m_phase1Slots.entryCount));
				updates[updateCount++] = { 5, 0, 1, DescriptorPtr(&entryCountView) };
			}
			if (m_occlusion || m_externalPyramidSource != nullptr)
			{
				pyramidView = graph->getTextureViewFromNodeSlot(nodeIndex, m_phase1Slots.pyramid);
				updates[updateCount++] = { 6, 0, 1, DescriptorPtr(&pyramidView) };
			}
			if (m_occlusion)
			{
				updates[updateCount++] = { 7, 0, 1, DescriptorPtr(&occludedView) };
				updates[updateCount++] = { 8, 0, 1, DescriptorPtr(&occludedArgsView) };
			}
			m_phase1Pass.reserveAndUpdateDescriptorSet(0, updates, updateCount);
		}
		if (m_occlusion)
		{
			TextureViewHandle pyramidView = graph->getTextureViewFromNodeSlot(m_phase2Node->getSortedIndex(), PHASE2_SLOT_PYRAMID);
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_constants.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&entriesView)},
				{2, 0, 1, DescriptorPtr(&list2View)},
				{3, 0, 1, DescriptorPtr(&args2View)},
				{4, 0, 1, DescriptorPtr(&boundsView)},
				{6, 0, 1, DescriptorPtr(&pyramidView)},
				{9, 0, 1, DescriptorPtr(&occludedView)}
			};
			m_phase2Pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));

			for (size_t i = 0; i < 2; ++i)
			{
				TextureViewHandle depth = graph->getTextureViewFromNodeSlot(m_buildPyramidNodes[i]->getSortedIndex(), PYRAMID_SLOT_DEPTH);
				m_pyramidBuilders[i].update(depth, m_depthSize, m_pyramid, m_pyramidCounter);
			}
		}
		return {};
	}

	void CullingStage::executeReset(const RenderGraphNodeExecutionContext& execContext)
	{
		m_resetPass.dispatch(execContext.cmdBuffer, 1, 1, 1);
	}

	void CullingStage::executePhase1(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_gpuEntryCount)
		{
			BufferHandle args = getGraph()->getBufferFromNodeSlot(m_phase1Node->getSortedIndex(), m_phase1Slots.entryArgs);
			m_phase1Pass.dispatchIndirect(execContext.cmdBuffer, args, 0);
			return;
		}

		uint32_t groups = min((m_entryCount + CULL_THREADGROUP_SIZE - 1) / CULL_THREADGROUP_SIZE, (uint32_t)CULL_MAX_DISPATCH_GROUPS);
		if (groups > 0)
		{
			m_phase1Pass.dispatch(execContext.cmdBuffer, groups, 1, 1);
		}
	}

	void CullingStage::executePhase2(const RenderGraphNodeExecutionContext& execContext)
	{
		m_phase2Pass.dispatchIndirect(execContext.cmdBuffer, m_occludedArgs, 0);
	}

	void CullingStage::executeBuildPyramid(size_t index, const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_skipPyramidBuilds)
		{
			return;
		}
		m_pyramidBuilders[index].dispatch(execContext.cmdBuffer);
	}

	void CullingStage::afterSubmit()
	{
		updateStats();
	}

	void CullingStage::updateStats()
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

			const char* data = (const char*)Gfx::map(gfx, m_statsReadback, 0, STATS_SIZE);
			uint32_t visibleCount;
			uint32_t visibleCount2 = 0;
			uint32_t occludedCount = 0;
			uint32_t bounds[8];
			uint32_t entryCount = m_entryCount;
			memcpy(&visibleCount, data + STATS_VISIBLE_OFFSET, sizeof(uint32_t));
			memcpy(bounds, data + STATS_BOUNDS_OFFSET, sizeof(bounds));
			if (m_gpuEntryCount)
			{
				memcpy(&entryCount, data + STATS_ENTRY_COUNT_OFFSET, sizeof(uint32_t));
			}
			if (m_occlusion)
			{
				memcpy(&visibleCount2, data + STATS_VISIBLE2_OFFSET, sizeof(uint32_t));
				memcpy(&occludedCount, data + STATS_OCCLUDED_OFFSET, sizeof(uint32_t));
			}
			Gfx::unmap(gfx, m_statsReadback, 0, 0);

			char counts[160];
			if (m_occlusion)
			{
				snprintf(counts, sizeof(counts), "%u + %u / %u entries visible (phase 1 + phase 2, %u retested in phase 2)", visibleCount, visibleCount2, entryCount, occludedCount);
			}
			else
			{
				snprintf(counts, sizeof(counts), "%u / %u entries visible", visibleCount, entryCount);
			}

			if (bounds[4] == 0)
			{
				YAPT_LOG_DEBUG("%s: %s, bounds empty", m_name, counts);
			}
			else
			{
				YAPT_LOG_DEBUG("%s: %s, bounds (%.3f, %.3f, %.3f) - (%.3f, %.3f, %.3f)", m_name, counts,
					orderedUintToFloat(bounds[0]), orderedUintToFloat(bounds[1]), orderedUintToFloat(bounds[2]),
					orderedUintToFloat(bounds[4]), orderedUintToFloat(bounds[5]), orderedUintToFloat(bounds[6]));
			}
		}

		uint64_t frame = getRenderer()->getFrameIndex();
		if (m_logStatsVar.get() == 0 || frame - m_lastStatsFrame < STATS_INTERVAL_IN_FRAMES)
		{
			return;
		}
		m_lastStatsFrame = frame;

		if (m_statsReadback == YAPT_NULL_HANDLE)
		{
			char name[96];
			snprintf(name, sizeof(name), "%s Stats Readback", m_name);
			m_statsReadback = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, STATS_SIZE, MemoryType::CPU_MAPPABLE_READBACK), ResourceStateDescription::defaultInitialResourceState(), name);
		}

		BufferReadbackDefinition copies[5];
		uint32_t copyCount = 0;
		auto addCopy = [&](BufferHandle src, size_t dstOffset, size_t size)
		{
			copies[copyCount].src = src;
			copies[copyCount].dst = m_statsReadback;
			copies[copyCount].def = { 0, dstOffset, size };
			++copyCount;
		};
		addCopy(m_visibleList.getBuffer(), STATS_VISIBLE_OFFSET, CULL_LIST_HEADER_SIZE_IN_BYTES);
		addCopy(m_bounds, STATS_BOUNDS_OFFSET, CULL_BOUNDS_SIZE_IN_BYTES);
		//the entry count buffer's owner gives it COPY_SOURCE usage
		if (m_gpuEntryCount)
		{
			addCopy(getGraph()->getBufferFromNodeSlot(m_phase1Node->getSortedIndex(), m_phase1Slots.entryCount), STATS_ENTRY_COUNT_OFFSET, sizeof(uint32_t));
		}
		if (m_occlusion)
		{
			addCopy(m_visibleList2.getBuffer(), STATS_VISIBLE2_OFFSET, CULL_LIST_HEADER_SIZE_IN_BYTES);
			addCopy(m_occludedList.getBuffer(), STATS_OCCLUDED_OFFSET, CULL_LIST_HEADER_SIZE_IN_BYTES);
		}

		ReadbackDefinitions defs = {};
		defs.bufferReadbackDefinitions = copies;
		defs.bufferReadbackCount = copyCount;

		m_statsFence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
		Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_statsFence);
	}

	RenderStageConnection CullingStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case CULLING_STAGE_CONNECTION_VISIBLE_PHASE1:
			conn = { m_phase1Node, PHASE1_SLOT_VISIBLE_LIST };
			break;
		case CULLING_STAGE_CONNECTION_VISIBLE_PHASE1_ARGS:
			conn = { m_phase1Node, PHASE1_SLOT_VISIBLE_ARGS };
			break;
		case CULLING_STAGE_CONNECTION_BOUNDS:
			conn = { getBoundsNode(), m_occlusion ? (size_t)PHASE2_SLOT_BOUNDS : (size_t)PHASE1_SLOT_BOUNDS };
			break;
		case CULLING_STAGE_CONNECTION_DEPTH_PYRAMID:
			assert(m_occlusion);
			conn = { m_buildPyramidNodes[1], PYRAMID_SLOT_PYRAMID };
			break;
		case CULLING_STAGE_CONNECTION_VISIBLE_PHASE2:
			assert(m_occlusion);
			conn = { m_phase2Node, PHASE2_SLOT_VISIBLE_LIST };
			break;
		case CULLING_STAGE_CONNECTION_VISIBLE_PHASE2_ARGS:
			assert(m_occlusion);
			conn = { m_phase2Node, PHASE2_SLOT_VISIBLE_ARGS };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void CullingStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		RenderGraph* graph = getGraph();
		switch (id)
		{
		case CULLING_STAGE_CONNECTION_ENTRIES:
			graph->createEdge(connection.node, connection.slot, m_phase1Node, PHASE1_SLOT_ENTRIES);
			if (m_occlusion)
			{
				graph->createEdge(connection.node, connection.slot, m_phase2Node, PHASE2_SLOT_ENTRIES);
			}
			break;
		case CULLING_STAGE_CONNECTION_ENTRY_COUNT:
			assert(m_gpuEntryCount);
			graph->createEdge(connection.node, connection.slot, m_phase1Node, m_phase1Slots.entryCount);
			break;
		case CULLING_STAGE_CONNECTION_ENTRY_ARGS:
			assert(m_gpuEntryCount);
			graph->createEdge(connection.node, connection.slot, m_phase1Node, m_phase1Slots.entryArgs);
			break;
		case CULLING_STAGE_CONNECTION_DEPTH_AFTER_PHASE1:
			assert(m_occlusion);
			graph->createEdge(connection.node, connection.slot, m_buildPyramidNodes[0], PYRAMID_SLOT_DEPTH);
			break;
		case CULLING_STAGE_CONNECTION_DEPTH_FINAL:
			assert(m_occlusion);
			graph->createEdge(connection.node, connection.slot, m_buildPyramidNodes[1], PYRAMID_SLOT_DEPTH);
			break;
		case CULLING_STAGE_CONNECTION_EXTERNAL_DEPTH_PYRAMID:
			assert(m_externalPyramidSource != nullptr);
			graph->createEdge(connection.node, connection.slot, m_phase1Node, m_phase1Slots.pyramid);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}

	CullingStage* createCullingStage(const CullingStageDesc& desc)
	{
		return new CullingStage(desc);
	}
}
