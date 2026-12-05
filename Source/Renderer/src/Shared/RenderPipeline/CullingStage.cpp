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
			RESET_SLOT_BOUNDS
		};

		enum Phase1Slots
		{
			PHASE1_SLOT_ENTRIES,
			PHASE1_SLOT_VISIBLE_LIST,
			PHASE1_SLOT_VISIBLE_ARGS,
			PHASE1_SLOT_BOUNDS,
			PHASE1_SLOT_ENTRY_COUNT,
			PHASE1_SLOT_ENTRY_ARGS
		};

		enum BuildPyramidSlots
		{
			PYRAMID_SLOT_DEPTH,
			PYRAMID_SLOT_PYRAMID,
			PYRAMID_SLOT_COUNTER
		};

		const uint32_t MIN_LIST_CAPACITY = 1024;
		const uint64_t STATS_INTERVAL_IN_FRAMES = 60;
		const size_t STATS_BOUNDS_OFFSET = CULL_LIST_HEADER_SIZE_IN_BYTES;
		const size_t STATS_ENTRY_COUNT_OFFSET = STATS_BOUNDS_OFFSET + CULL_BOUNDS_SIZE_IN_BYTES;
		const size_t STATS_SIZE = STATS_ENTRY_COUNT_OFFSET + 16;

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
	}

	CullingStage::CullingStage(const CullingStageDesc& desc)
		:m_boundsMask(desc.boundsMask),
		m_gpuEntryCount(desc.gpuEntryCount),
		m_occlusion(desc.occlusion),
		m_resetNode(nullptr),
		m_phase1Node(nullptr),
		m_visibleArgs(YAPT_NULL_HANDLE),
		m_bounds(YAPT_NULL_HANDLE),
		m_entryCount(0),
		m_mainView{},
		m_frustumEnabled(true),
		m_buildPyramidNode(nullptr),
		m_pyramid(YAPT_NULL_HANDLE),
		m_pyramidCounter(YAPT_NULL_HANDLE),
		m_pyramidMipCount(1),
		m_depthSize(1, 1),
		m_statsReadback(YAPT_NULL_HANDLE),
		m_statsFence(InvalidFenceHandle),
		m_lastStatsFrame(0)
	{
		snprintf(m_name, sizeof(m_name), "%s", desc.name != nullptr ? desc.name : "Culling");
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
		m_resetPass.init(getRenderer(), shaders->getShaderPipeline("cullReset"));
		m_resetPass.createPipelineState();
		m_phase1Pass.init(getRenderer(), shaders->getShaderPipeline(m_gpuEntryCount ? "cullPhase1GpuEntryCount" : "cullPhase1"));
		m_phase1Pass.createPipelineState();

		char name[96];
		snprintf(name, sizeof(name), "%s Constants", m_name);
		m_constants.init(data.pipelineLifetimeResources, name);
		snprintf(name, sizeof(name), "%s Visible List", m_name);
		m_visibleList.init(getRenderer()->getGfxHandle(), name, CULL_LIST_HEADER_SIZE_IN_BYTES, sizeof(uint32_t), MIN_LIST_CAPACITY);

		if (m_occlusion)
		{
			m_renderResolutionVar = config.getIntVariable(RVARNAME_RENDER_RESOLUTION);
			m_pyramidBuilder.init(getRenderer(), data.pipelineLifetimeResources);

			//the builds count finished groups in it and leave it at zero
			GfxApiHandle gfx = getRenderer()->getGfxHandle();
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
		{
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)}
			};
			m_resetNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<CullingStage*>(usrData)->executeReset(execContext);
				},
				this, "cullResetNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)}
			};
			size_t slotCount = m_gpuEntryCount ? countOf(slotdefs) : PHASE1_SLOT_ENTRY_COUNT;
			m_phase1Node = getGraph()->createComputeNode(slotCount, slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<CullingStage*>(usrData)->executePhase1(execContext);
				},
				this, "cullPhase1Node");
		}

		getGraph()->createEdge(m_resetNode, RESET_SLOT_VISIBLE_LIST, m_phase1Node, PHASE1_SLOT_VISIBLE_LIST);
		getGraph()->createEdge(m_resetNode, RESET_SLOT_VISIBLE_ARGS, m_phase1Node, PHASE1_SLOT_VISIBLE_ARGS);
		getGraph()->createEdge(m_resetNode, RESET_SLOT_BOUNDS, m_phase1Node, PHASE1_SLOT_BOUNDS);

		//read back for the stats
		getGraph()->markSlotUsedAfterGraph(m_phase1Node, PHASE1_SLOT_VISIBLE_LIST);
		getGraph()->markSlotUsedAfterGraph(m_phase1Node, PHASE1_SLOT_BOUNDS);

		if (m_occlusion)
		{
			//the slots declare the mip count, a resolution that changes it recompiles the graph (needsRecompile)
			m_pyramidMipCount = DepthPyramidBuilder::getMipCount(getRenderResolution());
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE, m_pyramidMipCount, 1)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE)}
			};
			m_buildPyramidNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<CullingStage*>(usrData)->executeBuildPyramid(execContext);
				},
				this, "buildDepthPyramidNode");

			//read by the next frame's culling
			getGraph()->markSlotUsedAfterGraph(m_buildPyramidNode, PYRAMID_SLOT_PYRAMID);
		}
	}

	bool CullingStage::needsRecompile()
	{
		return m_occlusion && DepthPyramidBuilder::getMipCount(getRenderResolution()) != m_pyramidMipCount;
	}

	uvec2 CullingStage::getRenderResolution()
	{
		ivec2 resolution = m_renderResolutionVar.getVec<ivec2p>();
		return uvec2((uint32_t)max(resolution.x, 1), (uint32_t)max(resolution.y, 1));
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

		RenderGraphResourceId pyramidId = m_buildPyramidNode->getRenderGraphResourceIdForSlot(PYRAMID_SLOT_PYRAMID);
		const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(pyramidId);
		char name[96];
		snprintf(name, sizeof(name), "%s Depth Pyramid", m_name);
		TextureDesc pyramidDesc(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, desc.resourceUsage, pyramidSize.x, pyramidSize.y, m_pyramidMipCount, 1);
		m_pyramid = data.resolutionDependantResourcesPool->requestTexture(pyramidDesc, name);
		getGraph()->setRenderGraphResourceTexture(pyramidId, m_pyramid);
	}

	void CullingStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraph* graph = getGraph();
		RenderGraphResourceId listId = m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_VISIBLE_LIST);
		RenderGraphResourceId argsId = m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_VISIBLE_ARGS);
		RenderGraphResourceId boundsId = m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_BOUNDS);
		graph->markExtraUsageFlagsForResource(listId, RESOURCE_USAGE_COPY_SOURCE);
		graph->markExtraUsageFlagsForResource(boundsId, RESOURCE_USAGE_COPY_SOURCE);

		char name[96];
		snprintf(name, sizeof(name), "%s Visible Args", m_name);
		m_visibleArgs = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(argsId).resourceUsage, sizeof(DispatchIndirectArguments)), name);
		graph->setRenderGraphResourceBuffer(argsId, m_visibleArgs);

		snprintf(name, sizeof(name), "%s Bounds", m_name);
		m_bounds = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(boundsId).resourceUsage, CULL_BOUNDS_SIZE_IN_BYTES), name);
		graph->setRenderGraphResourceBuffer(boundsId, m_bounds);

		m_visibleList.onRenderGraphCompiled(graph, listId);

		if (m_occlusion)
		{
			graph->setRenderGraphResourceBuffer(m_buildPyramidNode->getRenderGraphResourceIdForSlot(PYRAMID_SLOT_COUNTER), m_pyramidCounter);
		}
	}

	void CullingStage::shutdown()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_resetPass.deinit();
		m_phase1Pass.deinit();
		m_pyramidBuilder.deinit();
		if (m_pyramidCounter != YAPT_NULL_HANDLE)
		{
			Gfx::destroyBuffer(gfx, m_pyramidCounter);
			m_pyramidCounter = YAPT_NULL_HANDLE;
		}
		m_visibleList.release();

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

	void CullingStage::setMainView(const mat4& viewProjEngine, const mat4& viewProjPlatform, uint32_t includeMask)
	{
		if (m_freezeVar.get() != 0)
		{
			return;
		}

		vec4p* p = m_mainView.planes;
		MathUtils::extractFrustumPlanes(viewProjEngine, p[0], p[1], p[2], p[3], p[4], p[5]);
		m_mainView.prevWorldToClip = m_mainView.worldToClip;
		m_mainView.worldToClip = viewProjPlatform;
		m_mainView.includeMask = includeMask;
	}

	void CullingStage::setFrustumCullingEnabled(bool enabled)
	{
		m_frustumEnabled = enabled;
	}

	JobHandle CullingStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle CullingStage::update(const UpdateData& data)
	{
		m_visibleList.ensureCapacity(m_entryCount);

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderGraph* graph = getGraph();

		CullConstants* constants = m_constants.getData();
		constants->view = m_mainView;
		constants->view.flags = m_frustumEnabled ? (m_mainView.flags | CULL_VIEW_FLAG_FRUSTUM) : (m_mainView.flags & ~CULL_VIEW_FLAG_FRUSTUM);
		constants->entryCount = m_entryCount;
		constants->boundsMask = m_boundsMask;
		constants->listCapacity = m_visibleList.getCapacity();
		m_constants.flush();

		BufferViewHandle listView = getRawView(gfx, m_visibleList.getBuffer());
		BufferViewHandle argsView = getRawView(gfx, m_visibleArgs);
		BufferViewHandle boundsView = getRawView(gfx, m_bounds);
		{
			DescriptorSetUpdate updates[] = {
				{2, 0, 1, DescriptorPtr(&listView)},
				{3, 0, 1, DescriptorPtr(&argsView)},
				{4, 0, 1, DescriptorPtr(&boundsView)}
			};
			m_resetPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			size_t nodeIndex = m_phase1Node->getSortedIndex();
			BufferViewDesc entriesDesc;
			entriesDesc.structureStrideInBytes = CULL_ENTRY_SIZE_IN_BYTES;
			BufferViewHandle entriesView = Gfx::getBufferView(gfx, graph->getBufferFromNodeSlot(nodeIndex, PHASE1_SLOT_ENTRIES), entriesDesc);
			BufferViewHandle entryCountView = m_gpuEntryCount ? getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, PHASE1_SLOT_ENTRY_COUNT)) : YAPT_NULL_HANDLE;

			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_constants.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&entriesView)},
				{2, 0, 1, DescriptorPtr(&listView)},
				{3, 0, 1, DescriptorPtr(&argsView)},
				{4, 0, 1, DescriptorPtr(&boundsView)},
				{5, 0, 1, DescriptorPtr(&entryCountView)}
			};
			m_phase1Pass.reserveAndUpdateDescriptorSet(0, updates, m_gpuEntryCount ? countOf(updates) : countOf(updates) - 1);
		}
		if (m_occlusion)
		{
			TextureViewHandle depth = graph->getTextureViewFromNodeSlot(m_buildPyramidNode->getSortedIndex(), PYRAMID_SLOT_DEPTH);
			m_pyramidBuilder.update(depth, m_depthSize, m_pyramid, m_pyramidCounter);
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
			BufferHandle args = getGraph()->getBufferFromNodeSlot(m_phase1Node->getSortedIndex(), PHASE1_SLOT_ENTRY_ARGS);
			m_phase1Pass.dispatchIndirect(execContext.cmdBuffer, args, 0);
			return;
		}

		uint32_t groups = min((m_entryCount + CULL_THREADGROUP_SIZE - 1) / CULL_THREADGROUP_SIZE, (uint32_t)CULL_MAX_DISPATCH_GROUPS);
		if (groups > 0)
		{
			m_phase1Pass.dispatch(execContext.cmdBuffer, groups, 1, 1);
		}
	}

	void CullingStage::executeBuildPyramid(const RenderGraphNodeExecutionContext& execContext)
	{
		m_pyramidBuilder.dispatch(execContext.cmdBuffer);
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
			uint32_t bounds[8];
			uint32_t entryCount = m_entryCount;
			memcpy(&visibleCount, data, sizeof(uint32_t));
			memcpy(bounds, data + STATS_BOUNDS_OFFSET, sizeof(bounds));
			if (m_gpuEntryCount)
			{
				memcpy(&entryCount, data + STATS_ENTRY_COUNT_OFFSET, sizeof(uint32_t));
			}
			Gfx::unmap(gfx, m_statsReadback, 0, 0);

			if (bounds[4] == 0)
			{
				YAPT_LOG_DEBUG("%s: %u / %u entries visible, bounds empty", m_name, visibleCount, entryCount);
			}
			else
			{
				YAPT_LOG_DEBUG("%s: %u / %u entries visible, bounds (%.3f, %.3f, %.3f) - (%.3f, %.3f, %.3f)", m_name, visibleCount, entryCount,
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

		BufferReadbackDefinition copies[3];
		copies[0].src = m_visibleList.getBuffer();
		copies[0].dst = m_statsReadback;
		copies[0].def = { 0, 0, CULL_LIST_HEADER_SIZE_IN_BYTES };
		copies[1].src = m_bounds;
		copies[1].dst = m_statsReadback;
		copies[1].def = { 0, STATS_BOUNDS_OFFSET, CULL_BOUNDS_SIZE_IN_BYTES };
		//the entry count buffer's owner gives it COPY_SOURCE usage
		if (m_gpuEntryCount)
		{
			copies[2].src = getGraph()->getBufferFromNodeSlot(m_phase1Node->getSortedIndex(), PHASE1_SLOT_ENTRY_COUNT);
			copies[2].dst = m_statsReadback;
			copies[2].def = { 0, STATS_ENTRY_COUNT_OFFSET, sizeof(uint32_t) };
		}

		ReadbackDefinitions defs = {};
		defs.bufferReadbackDefinitions = copies;
		defs.bufferReadbackCount = m_gpuEntryCount ? 3 : 2;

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
			conn = { m_phase1Node, PHASE1_SLOT_BOUNDS };
			break;
		case CULLING_STAGE_CONNECTION_DEPTH_PYRAMID:
			assert(m_occlusion);
			conn = { m_buildPyramidNode, PYRAMID_SLOT_PYRAMID };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void CullingStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case CULLING_STAGE_CONNECTION_ENTRIES:
			getGraph()->createEdge(connection.node, connection.slot, m_phase1Node, PHASE1_SLOT_ENTRIES);
			break;
		case CULLING_STAGE_CONNECTION_ENTRY_COUNT:
			assert(m_gpuEntryCount);
			getGraph()->createEdge(connection.node, connection.slot, m_phase1Node, PHASE1_SLOT_ENTRY_COUNT);
			break;
		case CULLING_STAGE_CONNECTION_ENTRY_ARGS:
			assert(m_gpuEntryCount);
			getGraph()->createEdge(connection.node, connection.slot, m_phase1Node, PHASE1_SLOT_ENTRY_ARGS);
			break;
		case CULLING_STAGE_CONNECTION_DEPTH_FINAL:
			assert(m_occlusion);
			getGraph()->createEdge(connection.node, connection.slot, m_buildPyramidNode, PYRAMID_SLOT_DEPTH);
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
