#include <RealtimeRenderer/ReflectionStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>

namespace YAPT
{
	namespace
	{
		enum DepthSlots
		{
			DEPTH_SLOT_DEPTH,
			DEPTH_SLOT_PYRAMID,
			DEPTH_SLOT_COUNTER
		};

		enum TraceSlots
		{
			TRACE_SLOT_REFLECTION,
			TRACE_SLOT_STATS,
			TRACE_SLOT_PYRAMID,
			TRACE_SLOT_LIT_COLOR,
			TRACE_SLOT_SHADING_INFO,
			TRACE_SLOT_SURFACES,
			TRACE_SLOT_GI_LIGHT,
			TRACE_SLOT_GI_DIRECTION
		};

		enum AddSlots
		{
			ADD_SLOT_COLOR,
			ADD_SLOT_REFLECTION,
			ADD_SLOT_SHADING_INFO
		};

		const size_t STATS_SIZE_IN_BYTES = REFLECTION_STATS_COUNTERS * sizeof(uint32_t);
		const uint64_t STATS_INTERVAL_IN_FRAMES = 30;

		RenderGraphTextureSlotDefinition sampledTexture(ShaderStages stages, uint32_t mipCount = 1)
		{
			return RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, stages, mipCount, 1);
		}
	}

	ReflectionStage::ReflectionStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_giData(giData),
		m_depthNode(nullptr),
		m_traceNode(nullptr),
		m_addNode(nullptr),
		m_pyramid(YAPT_NULL_HANDLE),
		m_pyramidCounter(YAPT_NULL_HANDLE),
		m_pyramidMipCount(1),
		m_hasFullTextures(false),
		m_renderWidth(0),
		m_renderHeight(0),
		m_tracePushConstants{},
		m_statsBuffer(YAPT_NULL_HANDLE),
		m_statsReadback(YAPT_NULL_HANDLE),
		m_statsFence(InvalidFenceHandle),
		m_lastStatsFrame(0),
		m_lastStats{}
	{

	}

	ReflectionStage::~ReflectionStage()
	{

	}

	bool ReflectionStage::isEnabled() const
	{
		return m_screenTraceVar.get() != 0;
	}

	uint32_t ReflectionStage::calculatePyramidMipCount() const
	{
		const ivec2 resolution = m_renderResolutionVar.getVec<ivec2p>();
		return isEnabled() ? DepthPyramidBuilder::getMipCount(uvec2(glm::max(resolution, ivec2(1)))) : 1;
	}

	void ReflectionStage::initialize(const InitializeData& data)
	{
		const CRendererConfiguration& config = getRenderer()->getConcreteRendererConfiguration();
		m_screenTraceVar = config.getOptionsVariable(RVARNAME_REALTIME_REFLECTIONS_SCREEN_TRACE);
		m_maxRoughnessVar = config.getFloatVariable(RVARNAME_REALTIME_REFLECTIONS_MAX_ROUGHNESS);
		m_thicknessVar = config.getFloatVariable(RVARNAME_REALTIME_REFLECTIONS_THICKNESS);
		m_ambientVar = config.getFloatVariable(RVARNAME_REALTIME_LIGHTING_AMBIENT);
		m_logStatsVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_REFLECTIONS_LOG_STATS);
		m_renderResolutionVar = config.getIntVariable(RVARNAME_RENDER_RESOLUTION);

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		const uint32_t zeros[CULL_ENTRY_COUNT_SIZE_IN_BYTES / sizeof(uint32_t) + REFLECTION_STATS_COUNTERS] = {};
		m_pyramidBuilder.init(getRenderer(), data.pipelineLifetimeResources, DepthPyramidBuilder::Type::NEAREST);
		m_pyramidCounter = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_STORAGE_BUFFER | RESOURCE_USAGE_COPY_DESTINATION, CULL_ENTRY_COUNT_SIZE_IN_BYTES),
			{ RESOURCE_USAGE_COPY_DESTINATION, ACCESS_FLAGS_WRITE, SHADERSTAGE_NONE }, "Reflection Depth Pyramid Counter");
		Gfx::uploadBuffer(gfx, m_pyramidCounter, 0, CULL_ENTRY_COUNT_SIZE_IN_BYTES, zeros, GpuUploadStage::DURING_RENDER);
		m_statsBuffer = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_STORAGE_BUFFER | RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_COPY_SOURCE, STATS_SIZE_IN_BYTES),
			{ RESOURCE_USAGE_COPY_DESTINATION, ACCESS_FLAGS_WRITE, SHADERSTAGE_NONE }, "Reflection Stats");
		Gfx::uploadBuffer(gfx, m_statsBuffer, 0, STATS_SIZE_IN_BYTES, zeros, GpuUploadStage::DURING_RENDER);

		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()}
		};
		StaticSamplerEntry samplers[] =
		{
			{"g_colorSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::ANISOTROPIC_REPEAT)},
			{"g_screenSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_CLAMP)}
		};
		m_tracePass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectScreen"), samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_tracePass.createPipelineState();

		m_addPass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectAdd"), nullptr, 0);
		BlendTargetDescription& blending = m_addPass.getPipelineStateHelper().setDefaults(1, true).blendTargetDescriptions[0];
		blending.srcColor = BlendFactor::ONE;
		blending.dstColor = BlendFactor::ONE;
		blending.srcAlpha = BlendFactor::ZERO;
	}

	void ReflectionStage::createNodes()
	{
		m_hasFullTextures = isEnabled();
		m_pyramidMipCount = calculatePyramidMipCount();
		createDepthNode();
		createTraceNode();
		createAddNode();

		RenderGraph* graph = getGraph();
		graph->createEdge(m_depthNode, DEPTH_SLOT_PYRAMID, m_traceNode, TRACE_SLOT_PYRAMID);
		graph->createEdge(m_traceNode, TRACE_SLOT_REFLECTION, m_addNode, ADD_SLOT_REFLECTION);
		graph->createEdge(m_traceNode, TRACE_SLOT_LIT_COLOR, m_addNode, ADD_SLOT_COLOR);
		graph->markSlotUsedAfterGraph(m_depthNode, DEPTH_SLOT_COUNTER);
		graph->markSlotUsedAfterGraph(m_traceNode, TRACE_SLOT_STATS);
	}

	void ReflectionStage::createDepthNode()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE, m_pyramidMipCount, 1)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE)}
		};
		m_depthNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				ReflectionStage* stage = static_cast<ReflectionStage*>(usrData);
				if (stage->m_hasFullTextures)
				{
					stage->m_pyramidBuilder.dispatch(execContext.cmdBuffer);
				}
			},
			this, "reflectDepth");
	}

	void ReflectionStage::createTraceNode()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE, m_pyramidMipCount)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)}
		};
		m_traceNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<ReflectionStage*>(usrData)->executeTrace(execContext);
			},
			this, "reflectScreen");
	}

	void ReflectionStage::createAddNode()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_RENDER_TARGET_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_FRAGMENT, 1, 1)},
			{sampledTexture(SHADERSTAGE_FRAGMENT)},
			{sampledTexture(SHADERSTAGE_FRAGMENT)}
		};
		m_addNode = getGraph()->createRenderNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<ReflectionStage*>(usrData)->executeAdd(execContext);
			},
			this, "reflectAdd");
	}

	bool ReflectionStage::needsRecompile()
	{
		return isEnabled() != m_hasFullTextures || calculatePyramidMipCount() != m_pyramidMipCount;
	}

	void ReflectionStage::shutdown()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_pyramidBuilder.deinit();
		m_tracePass.deinit();
		m_addPass.deinit();
		Gfx::destroyBuffer(gfx, m_pyramidCounter);
		m_pyramidCounter = YAPT_NULL_HANDLE;
		Gfx::destroyBuffer(gfx, m_statsBuffer);
		m_statsBuffer = YAPT_NULL_HANDLE;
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

	void ReflectionStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_addPass.setRenderPass(m_addNode);

		RenderGraph* graph = getGraph();
		const RenderGraphResourceId statsId = m_traceNode->getRenderGraphResourceIdForSlot(TRACE_SLOT_STATS);
		graph->markExtraUsageFlagsForResource(statsId, RESOURCE_USAGE_COPY_SOURCE);
		graph->setRenderGraphResourceBuffer(statsId, m_statsBuffer);
		graph->setRenderGraphResourceBuffer(m_depthNode->getRenderGraphResourceIdForSlot(DEPTH_SLOT_COUNTER), m_pyramidCounter);
	}

	void ReflectionStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;
		const uvec2 size = m_hasFullTextures ? uvec2(m_renderWidth, m_renderHeight) : uvec2(1);
		const uvec2 pyramidSize = DepthPyramidBuilder::getPyramidSize(size);

		RenderGraph* graph = getGraph();
		const RenderGraphResourceId pyramidId = m_depthNode->getRenderGraphResourceIdForSlot(DEPTH_SLOT_PYRAMID);
		const TextureDesc pyramidDesc(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, graph->getRenderGraphResourceDescription(pyramidId).resourceUsage, pyramidSize.x, pyramidSize.y, m_pyramidMipCount, 1);
		m_pyramid = data.resolutionDependantResourcesPool->requestTexture(pyramidDesc, "Reflection Depth Pyramid");
		graph->setRenderGraphResourceTexture(pyramidId, m_pyramid);

		const RenderGraphResourceId reflectionId = m_traceNode->getRenderGraphResourceIdForSlot(TRACE_SLOT_REFLECTION);
		const RenderGraphResourceDescription& desc = graph->getRenderGraphResourceDescription(reflectionId);
		const TextureDesc reflectionDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, size.x, size.y, 1, 1);
		graph->setRenderGraphResourceTexture(reflectionId, data.resolutionDependantResourcesPool->requestTexture(reflectionDesc, "Reflected Light"));

		m_addPass.setViewportSize(m_renderWidth, m_renderHeight);
		m_addPass.createPsoIfRenderPassChanged();
	}

	JobHandle ReflectionStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ReflectionStage::update(const UpdateData& data)
	{
		if (!m_hasFullTextures)
		{
			return {};
		}
		const bool statsAreDue = m_statsFence == InvalidFenceHandle && getRenderer()->getFrameIndex() - m_lastStatsFrame >= STATS_INTERVAL_IN_FRAMES;
		m_tracePushConstants.ambient = m_ambientVar.get();
		m_tracePushConstants.maxRoughness = m_maxRoughnessVar.get();
		m_tracePushConstants.thickness = m_thicknessVar.get();
		m_tracePushConstants.countsStats = m_logStatsVar.get() != 0 && statsAreDue;

		RenderGraph* graph = getGraph();
		m_pyramidBuilder.update(graph->getTextureViewFromNodeSlot(m_depthNode->getSortedIndex(), DEPTH_SLOT_DEPTH), uvec2(m_renderWidth, m_renderHeight), m_pyramid, m_pyramidCounter);
		updateTracePass();

		TextureViewHandle reflection = graph->getTextureViewFromNodeSlot(m_addNode->getSortedIndex(), ADD_SLOT_REFLECTION);
		TextureViewHandle shadingInfo = graph->getTextureViewFromNodeSlot(m_addNode->getSortedIndex(), ADD_SLOT_SHADING_INFO);
		DescriptorSetUpdate updates[] = {
			{5, 0, 1, DescriptorPtr(&shadingInfo)},
			{112, 0, 1, DescriptorPtr(&reflection)}
		};
		m_addPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		return {};
	}

	void ReflectionStage::updateTracePass()
	{
		RenderGraph* graph = getGraph();
		const size_t nodeIndex = m_traceNode->getSortedIndex();
		BufferViewDesc rawDesc;
		rawDesc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		TextureViewHandle reflection = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_REFLECTION);
		BufferViewHandle stats = Gfx::getBufferView(getRenderer()->getGfxHandle(), m_statsBuffer, rawDesc);
		TextureViewHandle pyramid = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_PYRAMID);
		TextureViewHandle litColor = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_LIT_COLOR);
		TextureViewHandle shadingInfo = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_SHADING_INFO);
		TextureViewHandle surfaces = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_SURFACES);
		TextureViewHandle giLight = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_GI_LIGHT);
		TextureViewHandle giDirection = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_GI_DIRECTION);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{5, 0, 1, DescriptorPtr(&shadingInfo)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{72, 0, 1, DescriptorPtr(&giLight)},
			{73, 0, 1, DescriptorPtr(&giDirection)},
			{99, 0, 1, DescriptorPtr(&surfaces)},
			{109, 0, 1, DescriptorPtr(&pyramid)},
			{110, 0, 1, DescriptorPtr(&litColor)},
			{111, 0, 1, DescriptorPtr(&reflection)},
			{114, 0, 1, DescriptorPtr(&stats)}
		};
		m_tracePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_tracePass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
	}

	void ReflectionStage::executeTrace(const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_hasFullTextures)
		{
			return;
		}
		m_tracePass.bindForDispatch(execContext.cmdBuffer);
		m_tracePass.pushConstants(execContext.cmdBuffer, &m_tracePushConstants, sizeof(m_tracePushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, (m_renderWidth + REFLECTION_GROUP_SIZE - 1) / REFLECTION_GROUP_SIZE, (m_renderHeight + REFLECTION_GROUP_SIZE - 1) / REFLECTION_GROUP_SIZE, 1);
	}

	void ReflectionStage::executeAdd(const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_hasFullTextures || m_sceneResources->getDebugView() == REALTIME_DEBUG_VIEW_OPTION_DIFFUSE_LIGHTING)
		{
			return;
		}
		const AddPushConstants constants = { m_tracePushConstants.maxRoughness };
		m_addPass.drawFullscreenPass(execContext.cmdBuffer, &constants, sizeof(constants));
	}

	void ReflectionStage::afterSubmit()
	{
		updateStats();
	}

	void ReflectionStage::updateStats()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		if (m_statsFence != InvalidFenceHandle)
		{
			if (Gfx::getFenceState(gfx, m_statsFence) == FenceState::Signaled)
			{
				Gfx::freeFence(gfx, m_statsFence);
				m_statsFence = InvalidFenceHandle;
				logStats();
			}
			return;
		}
		if (!m_hasFullTextures || m_tracePushConstants.countsStats == 0)
		{
			return;
		}
		m_lastStatsFrame = getRenderer()->getFrameIndex();
		if (m_statsReadback == YAPT_NULL_HANDLE)
		{
			m_statsReadback = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, STATS_SIZE_IN_BYTES, MemoryType::CPU_MAPPABLE_READBACK), ResourceStateDescription::defaultInitialResourceState(), "Reflection Stats Readback");
		}
		BufferReadbackDefinition copy;
		copy.src = m_statsBuffer;
		copy.dst = m_statsReadback;
		copy.def = { 0, 0, STATS_SIZE_IN_BYTES };
		ReadbackDefinitions defs = {};
		defs.bufferReadbackDefinitions = &copy;
		defs.bufferReadbackCount = 1;
		m_statsFence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
		Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_statsFence);
	}

	void ReflectionStage::logStats()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		uint32_t stats[REFLECTION_STATS_COUNTERS];
		memcpy(stats, Gfx::map(gfx, m_statsReadback, 0, STATS_SIZE_IN_BYTES), STATS_SIZE_IN_BYTES);
		Gfx::unmap(gfx, m_statsReadback, 0, 0);

		uint32_t counts[REFLECTION_STATS_COUNTERS];
		uint32_t rays = 0;
		for (uint32_t i = 0; i < REFLECTION_STATS_COUNTERS; ++i)
		{
			counts[i] = stats[i] - m_lastStats[i];
			m_lastStats[i] = stats[i];
			rays += i < REFLECTION_STATS_STEPS ? counts[i] : 0;
		}
		const float percent = 100.f / glm::max(rays, 1u);
		YAPT_LOG_DEBUG("Realtime reflections: %u rays with %.1f steps on average, %.1f %% hit the screen, %.1f %% the sky, %.1f %% left the screen, %.1f %% ended behind something, %.1f %% ran out of steps", rays,
			(float)counts[REFLECTION_STATS_STEPS] / glm::max(rays, 1u), percent * counts[SCREEN_RAY_HIT], percent * counts[SCREEN_RAY_SKY], percent * counts[SCREEN_RAY_LEFT_SCREEN],
			percent * counts[SCREEN_RAY_BEHIND], percent * counts[SCREEN_RAY_OUT_OF_STEPS]);
	}

	RenderStageConnection ReflectionStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case REFLECTION_STAGE_CONNECTION_COLOR:
			conn = { m_addNode, ADD_SLOT_COLOR };
			break;
		case REFLECTION_STAGE_CONNECTION_REFLECTION:
			conn = { m_traceNode, TRACE_SLOT_REFLECTION };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void ReflectionStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case REFLECTION_STAGE_CONNECTION_LIT_COLOR:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_LIT_COLOR);
			break;
		case REFLECTION_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_depthNode, DEPTH_SLOT_DEPTH);
			break;
		case REFLECTION_STAGE_CONNECTION_SHADING_INFO:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_SHADING_INFO);
			getGraph()->createEdge(connection.node, connection.slot, m_addNode, ADD_SLOT_SHADING_INFO);
			break;
		case REFLECTION_STAGE_CONNECTION_SURFACES:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_SURFACES);
			break;
		case REFLECTION_STAGE_CONNECTION_GI_LIGHT:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_GI_LIGHT);
			break;
		case REFLECTION_STAGE_CONNECTION_GI_DIRECTION:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_GI_DIRECTION);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
