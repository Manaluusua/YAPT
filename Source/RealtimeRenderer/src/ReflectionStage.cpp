#include <RealtimeRenderer/ReflectionStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneGpuData.h>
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
			TRACE_SLOT_RAY_LIGHT,
			TRACE_SLOT_RAYS,
			TRACE_SLOT_HIT_DISPLACEMENT,
			TRACE_SLOT_STATS,
			TRACE_SLOT_PYRAMID,
			TRACE_SLOT_LIT_COLOR,
			TRACE_SLOT_SHADING_INFO,
			TRACE_SLOT_SURFACES,
			TRACE_SLOT_DISPLACEMENT,
			TRACE_SLOT_GI_LIGHT,
			TRACE_SLOT_GI_DIRECTION,
			TRACE_SLOT_ENVIRONMENT,
			TRACE_SLOT_FINE_ENVIRONMENT,
			TRACE_SLOT_RAY_LIST,
			TRACE_SLOT_RAY_COUNTS
		};

		enum CountSlots
		{
			COUNT_SLOT_RAY_COUNTS,
			COUNT_SLOT_ARGUMENTS
		};

		enum RaysSlots
		{
			RAYS_SLOT_CACHE, //+ WorldCacheStage::CacheBuffer
			RAYS_SLOT_RAY_LIGHT = RAYS_SLOT_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT,
			RAYS_SLOT_RAYS,
			RAYS_SLOT_HIT_DISPLACEMENT,
			RAYS_SLOT_STATS,
			RAYS_SLOT_RAY_LIST,
			RAYS_SLOT_RAY_COUNTS,
			RAYS_SLOT_ARGUMENTS,
			RAYS_SLOT_VISIBILITY,
			RAYS_SLOT_LIT_COLOR,
			RAYS_SLOT_SHADING_INFO,
			RAYS_SLOT_SURFACES,
			RAYS_SLOT_GI_LIGHT,
			RAYS_SLOT_GI_DIRECTION,
			RAYS_SLOT_ENVIRONMENT,
			RAYS_SLOT_FINE_ENVIRONMENT
		};

		enum ResolveSlots
		{
			RESOLVE_SLOT_LIGHT,
			RESOLVE_SLOT_REFLECTED_POINT,
			RESOLVE_SLOT_RAY_LIGHT,
			RESOLVE_SLOT_RAYS,
			RESOLVE_SLOT_HIT_DISPLACEMENT,
			RESOLVE_SLOT_SHADING_INFO,
			RESOLVE_SLOT_SURFACES,
			RESOLVE_SLOT_GI_LIGHT,
			RESOLVE_SLOT_GI_DIRECTION
		};

		enum AverageSlots
		{
			AVERAGE_SLOT_LIGHT,
			AVERAGE_SLOT_HISTORY,
			AVERAGE_SLOT_VIEW,
			AVERAGE_SLOT_NEW_LIGHT,
			AVERAGE_SLOT_REFLECTED_POINT,
			AVERAGE_SLOT_SHADING_INFO,
			AVERAGE_SLOT_SURFACES,
			AVERAGE_SLOT_PREVIOUS_SURFACES,
			AVERAGE_SLOT_DISPLACEMENT,
			AVERAGE_SLOT_PREVIOUS_LIGHT,
			AVERAGE_SLOT_PREVIOUS_HISTORY
		};

		enum AddSlots
		{
			ADD_SLOT_COLOR,
			ADD_SLOT_REFLECTION,
			ADD_SLOT_SHADING_INFO
		};

		const size_t STATS_SIZE_IN_BYTES = REFLECTION_STATS_COUNTERS * sizeof(uint32_t);
		const size_t RAY_COUNTS_SIZE_IN_BYTES = REFLECTION_RAYS_COUNTERS * sizeof(uint32_t);
		const uint64_t STATS_INTERVAL_IN_FRAMES = 30;

		RenderGraphTextureSlotDefinition sampledTexture(ShaderStages stages, uint32_t mipCount = 1)
		{
			return RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, stages, mipCount, 1);
		}

		RenderGraphTextureSlotDefinition writtenTexture(ResourceFormat format, AccessFlags access = ACCESS_FLAGS_WRITE)
		{
			return RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, format, RESOURCE_USAGE_STORAGE_TEXTURE, access, SHADERSTAGE_COMPUTE, 1, 1);
		}

		RenderGraphBufferSlotDefinition storageBuffer(AccessFlags access)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, access, SHADERSTAGE_COMPUTE);
		}

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}

		uvec2 getGroupCount(uvec2 size)
		{
			return (size + uvec2(REFLECTION_GROUP_SIZE - 1)) / uvec2(REFLECTION_GROUP_SIZE);
		}
	}

	ReflectionStage::ReflectionStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_giData(giData),
		m_depthNode(nullptr),
		m_traceNode(nullptr),
		m_countNode(nullptr),
		m_raysNode(nullptr),
		m_resolveNode(nullptr),
		m_averageNode(nullptr),
		m_addNode(nullptr),
		m_pyramid(YAPT_NULL_HANDLE),
		m_pyramidCounter(YAPT_NULL_HANDLE),
		m_pyramidMipCount(1),
		m_rayList(YAPT_NULL_HANDLE),
		m_rayCounts(YAPT_NULL_HANDLE),
		m_rayArguments(YAPT_NULL_HANDLE),
		m_averages{},
		m_currentAverage(0),
		m_isAverageValid(false),
		m_hasFullTextures(false),
		m_hasHistoryView(false),
		m_hasRayList(false),
		m_runs(false),
		m_tracesRays(false),
		m_raySpacing(1),
		m_renderWidth(0),
		m_renderHeight(0),
		m_tracePushConstants{},
		m_raysPushConstants{},
		m_resolvePushConstants{},
		m_averagePushConstants{},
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
		return m_giData->usesReflections();
	}

	bool ReflectionStage::isHistoryViewSelected() const
	{
		return isEnabled() && m_sceneResources->getDebugView() == REALTIME_DEBUG_VIEW_OPTION_REFLECTION_HISTORY;
	}

	uint32_t ReflectionStage::calculatePyramidMipCount() const
	{
		const ivec2 resolution = m_renderResolutionVar.getVec<ivec2p>();
		return isEnabled() ? DepthPyramidBuilder::getMipCount(uvec2(glm::max(resolution, ivec2(1)))) : 1;
	}

	uint32_t ReflectionStage::calculateRaySpacing() const
	{
		return m_resolutionVar.get() == 0 ? 2 : 1;
	}

	void ReflectionStage::initialize(const InitializeData& data)
	{
		const CRendererConfiguration& config = getRenderer()->getConcreteRendererConfiguration();
		m_resolutionVar = config.getOptionsVariable(RVARNAME_REALTIME_REFLECTIONS_RESOLUTION);
		m_maxRoughnessVar = config.getFloatVariable(RVARNAME_REALTIME_REFLECTIONS_MAX_ROUGHNESS);
		m_thicknessVar = config.getFloatVariable(RVARNAME_REALTIME_REFLECTIONS_THICKNESS);
		m_logStatsVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_REFLECTIONS_LOG_STATS);
		m_reuseRaysVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_REFLECTIONS_REUSE_RAYS);
		m_historyVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_REFLECTIONS_HISTORY);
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
		m_rayCounts = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_STORAGE_BUFFER | RESOURCE_USAGE_COPY_DESTINATION, RAY_COUNTS_SIZE_IN_BYTES),
			{ RESOURCE_USAGE_COPY_DESTINATION, ACCESS_FLAGS_WRITE, SHADERSTAGE_NONE }, "Reflection Ray Counts");
		Gfx::uploadBuffer(gfx, m_rayCounts, 0, RAY_COUNTS_SIZE_IN_BYTES, zeros, GpuUploadStage::DURING_RENDER);

		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		StaticSamplerEntry samplers[] =
		{
			{"g_colorSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::ANISOTROPIC_REPEAT)}
		};
		m_tracePass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectScreen"), samplers, countOf(samplers), explicitDescSetDefs, 1);
		m_tracePass.createPipelineState();
		if (m_giData->isSupported())
		{
			m_countPass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectCountRays"), nullptr, 0);
			m_countPass.createPipelineState();
			m_raysPass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectRays"), samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
			m_raysPass.createPipelineState();
		}
		m_resolvePass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectResolve"), nullptr, 0);
		m_resolvePass.createPipelineState();
		m_averagePass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectAverage"), nullptr, 0);
		m_averagePass.createPipelineState();

		m_addPass.init(getRenderer(), shaders->getShaderPipeline("realtimeReflectAdd"), nullptr, 0);
		BlendTargetDescription& blending = m_addPass.getPipelineStateHelper().setDefaults(1, true).blendTargetDescriptions[0];
		blending.srcColor = BlendFactor::ONE;
		blending.dstColor = BlendFactor::ONE;
		blending.srcAlpha = BlendFactor::ZERO;
	}

	void ReflectionStage::createNodes()
	{
		m_hasFullTextures = isEnabled();
		m_hasHistoryView = isHistoryViewSelected();
		m_hasRayList = m_giData->usesRayTracedReflections();
		m_pyramidMipCount = calculatePyramidMipCount();
		m_raySpacing = calculateRaySpacing();
		createDepthNode();
		createTraceNode();
		createRayNodes();
		createResolveNode();
		createAverageNode();
		createAddNode();

		RenderGraph* graph = getGraph();
		graph->createEdge(m_depthNode, DEPTH_SLOT_PYRAMID, m_traceNode, TRACE_SLOT_PYRAMID);
		graph->createEdge(m_traceNode, TRACE_SLOT_RAY_COUNTS, m_countNode, COUNT_SLOT_RAY_COUNTS);
		graph->createEdge(m_countNode, COUNT_SLOT_RAY_COUNTS, m_raysNode, RAYS_SLOT_RAY_COUNTS);
		graph->createEdge(m_countNode, COUNT_SLOT_ARGUMENTS, m_raysNode, RAYS_SLOT_ARGUMENTS);
		graph->createEdge(m_traceNode, TRACE_SLOT_RAY_LIST, m_raysNode, RAYS_SLOT_RAY_LIST);
		graph->createEdge(m_traceNode, TRACE_SLOT_STATS, m_raysNode, RAYS_SLOT_STATS);
		graph->createEdge(m_traceNode, TRACE_SLOT_RAY_LIGHT, m_raysNode, RAYS_SLOT_RAY_LIGHT);
		graph->createEdge(m_traceNode, TRACE_SLOT_RAYS, m_raysNode, RAYS_SLOT_RAYS);
		graph->createEdge(m_traceNode, TRACE_SLOT_HIT_DISPLACEMENT, m_raysNode, RAYS_SLOT_HIT_DISPLACEMENT);
		graph->createEdge(m_raysNode, RAYS_SLOT_RAY_LIGHT, m_resolveNode, RESOLVE_SLOT_RAY_LIGHT);
		graph->createEdge(m_raysNode, RAYS_SLOT_RAYS, m_resolveNode, RESOLVE_SLOT_RAYS);
		graph->createEdge(m_raysNode, RAYS_SLOT_HIT_DISPLACEMENT, m_resolveNode, RESOLVE_SLOT_HIT_DISPLACEMENT);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_LIGHT, m_averageNode, AVERAGE_SLOT_NEW_LIGHT);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_REFLECTED_POINT, m_averageNode, AVERAGE_SLOT_REFLECTED_POINT);
		graph->createEdge(m_averageNode, AVERAGE_SLOT_LIGHT, m_addNode, ADD_SLOT_REFLECTION);
		graph->createEdge(m_traceNode, TRACE_SLOT_LIT_COLOR, m_raysNode, RAYS_SLOT_LIT_COLOR);
		graph->createEdge(m_raysNode, RAYS_SLOT_LIT_COLOR, m_addNode, ADD_SLOT_COLOR);
		graph->markSlotUsedAfterGraph(m_depthNode, DEPTH_SLOT_COUNTER);
		graph->markSlotUsedAfterGraph(m_raysNode, RAYS_SLOT_STATS);
		graph->markSlotUsedAfterGraph(m_raysNode, RAYS_SLOT_RAY_COUNTS);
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
				if (stage->m_runs)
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
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT)},
			{writtenTexture(ResourceFormat::RG32_UINT)},
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT)},
			{storageBuffer(ACCESS_FLAGS_READ_WRITE)},
			{sampledTexture(SHADERSTAGE_COMPUTE, m_pyramidMipCount)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{storageBuffer(ACCESS_FLAGS_WRITE)},
			{storageBuffer(ACCESS_FLAGS_READ_WRITE)}
		};
		m_traceNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				ReflectionStage* stage = static_cast<ReflectionStage*>(usrData);
				stage->dispatch(stage->m_tracePass, &stage->m_tracePushConstants, sizeof(stage->m_tracePushConstants), stage->m_raySpacing, execContext);
			},
			this, "reflectScreen");
	}

	void ReflectionStage::createRayNodes()
	{
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { {storageBuffer(ACCESS_FLAGS_READ_WRITE)}, {storageBuffer(ACCESS_FLAGS_WRITE)} };
			m_countNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ReflectionStage* stage = static_cast<ReflectionStage*>(usrData);
					if (stage->m_tracesRays)
					{
						stage->m_countPass.dispatch(execContext.cmdBuffer, 1, 1, 1);
					}
				},
				this, "reflectCountRays");
		}
		const RenderGraphNodeSlotDefinition cache = { WorldCacheStage::getBufferSlotDefinition() };
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			cache, cache, cache, cache, cache,
			//only the ray traced ones are written
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT, ACCESS_FLAGS_READ_WRITE)},
			{writtenTexture(ResourceFormat::RG32_UINT, ACCESS_FLAGS_READ_WRITE)},
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT, ACCESS_FLAGS_READ_WRITE)},
			{storageBuffer(ACCESS_FLAGS_READ_WRITE)},
			{storageBuffer(ACCESS_FLAGS_READ)},
			{storageBuffer(ACCESS_FLAGS_READ)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)}
		};
		m_raysNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<ReflectionStage*>(usrData)->executeRays(execContext);
			},
			this, "reflectRays");
	}

	void ReflectionStage::createResolveNode()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT)},
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)}
		};
		m_resolveNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				ReflectionStage* stage = static_cast<ReflectionStage*>(usrData);
				stage->dispatch(stage->m_resolvePass, &stage->m_resolvePushConstants, sizeof(stage->m_resolvePushConstants), 1, execContext);
			},
			this, "reflectResolve");
	}

	void ReflectionStage::createAverageNode()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT)},
			{writtenTexture(ResourceFormat::R32_UINT)},
			{writtenTexture(ResourceFormat::RGBA16_SFLOAT)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{sampledTexture(SHADERSTAGE_COMPUTE)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_UINT, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
		};
		m_averageNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				ReflectionStage* stage = static_cast<ReflectionStage*>(usrData);
				stage->dispatch(stage->m_averagePass, &stage->m_averagePushConstants, sizeof(stage->m_averagePushConstants), 1, execContext);
			},
			this, "reflectAverage");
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
		return isEnabled() != m_hasFullTextures || isHistoryViewSelected() != m_hasHistoryView || m_giData->usesRayTracedReflections() != m_hasRayList || calculatePyramidMipCount() != m_pyramidMipCount || calculateRaySpacing() != m_raySpacing;
	}

	void ReflectionStage::shutdown()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_pyramidBuilder.deinit();
		m_tracePass.deinit();
		if (m_giData->isSupported())
		{
			m_countPass.deinit();
			m_raysPass.deinit();
		}
		m_resolvePass.deinit();
		m_averagePass.deinit();
		m_addPass.deinit();
		Gfx::destroyBuffer(gfx, m_pyramidCounter);
		m_pyramidCounter = YAPT_NULL_HANDLE;
		Gfx::destroyBuffer(gfx, m_statsBuffer);
		m_statsBuffer = YAPT_NULL_HANDLE;
		Gfx::destroyBuffer(gfx, m_rayCounts);
		m_rayCounts = YAPT_NULL_HANDLE;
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
		graph->setRenderGraphResourceBuffer(m_traceNode->getRenderGraphResourceIdForSlot(TRACE_SLOT_RAY_COUNTS), m_rayCounts);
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

		auto setTexture = [&](RenderGraphNode* node, uint32_t slot, uvec2 textureSize, const char* name)
			{
				const RenderGraphResourceId id = node->getRenderGraphResourceIdForSlot(slot);
				const RenderGraphResourceDescription& desc = graph->getRenderGraphResourceDescription(id);
				const TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, textureSize.x, textureSize.y, 1, 1);
				graph->setRenderGraphResourceTexture(id, data.resolutionDependantResourcesPool->requestTexture(textureDesc, name));
			};
		const uvec2 rayCount = (size + uvec2(m_raySpacing - 1)) / uvec2(m_raySpacing);
		setTexture(m_traceNode, TRACE_SLOT_RAY_LIGHT, rayCount, "Reflection Ray Light");
		setTexture(m_traceNode, TRACE_SLOT_RAYS, rayCount, "Reflection Rays");
		setTexture(m_traceNode, TRACE_SLOT_HIT_DISPLACEMENT, rayCount, "Reflection Hit Displacement");
		auto setBuffer = [&](RenderGraphNode* node, uint32_t slot, size_t sizeInBytes, const char* name)
			{
				const RenderGraphResourceId id = node->getRenderGraphResourceIdForSlot(slot);
				const BufferHandle buffer = data.resolutionDependantResourcesPool->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(id).resourceUsage, sizeInBytes), name);
				graph->setRenderGraphResourceBuffer(id, buffer);
				return buffer;
			};
		m_rayList = setBuffer(m_traceNode, TRACE_SLOT_RAY_LIST, m_hasRayList ? size_t(rayCount.x) * rayCount.y * sizeof(uint32_t) : sizeof(uint32_t), "Reflection Ray List");
		m_rayArguments = setBuffer(m_countNode, COUNT_SLOT_ARGUMENTS, sizeof(DispatchIndirectArguments), "Reflection Ray Args");
		setTexture(m_resolveNode, RESOLVE_SLOT_LIGHT, size, "New Reflected Light");
		setTexture(m_resolveNode, RESOLVE_SLOT_REFLECTED_POINT, size, "Reflected Points");
		setTexture(m_averageNode, AVERAGE_SLOT_VIEW, m_hasHistoryView ? size : uvec2(1), "Reflection History View");

		const ResourceUsage usage = RESOURCE_USAGE_STORAGE_TEXTURE | RESOURCE_USAGE_SAMPLED_TEXTURE;
		const ResourceFormat formats[] = { ResourceFormat::RGBA16_SFLOAT, ResourceFormat::R32_UINT };
		const char* const names[][2] = { { "Reflected Light 0", "Reflection History 0" }, { "Reflected Light 1", "Reflection History 1" } };
		for (size_t i = 0; i < 2; ++i)
		{
			for (size_t k = 0; k < 2; ++k)
			{
				const TextureHandle previous = m_averages[i][k];
				m_averages[i][k] = data.resolutionDependantResourcesPool->requestTexture(TextureDesc(ResourceDimension::TEXTURE_2D, formats[k], usage, size.x, size.y, 1, 1), names[i][k]);
				m_isAverageValid = m_isAverageValid && m_averages[i][k] == previous;
			}
		}
		bindAverages();

		m_addPass.setViewportSize(m_renderWidth, m_renderHeight);
		m_addPass.createPsoIfRenderPassChanged();
	}

	void ReflectionStage::bindAverages()
	{
		RenderGraph* graph = getGraph();
		const TextureHandle* current = m_averages[m_currentAverage];
		const TextureHandle* previous = m_averages[1 - m_currentAverage];
		graph->setRenderGraphResourceTexture(m_averageNode->getRenderGraphResourceIdForSlot(AVERAGE_SLOT_LIGHT), current[0]);
		graph->setRenderGraphResourceTexture(m_averageNode->getRenderGraphResourceIdForSlot(AVERAGE_SLOT_HISTORY), current[1]);
		graph->setRenderGraphResourceTexture(m_averageNode->getRenderGraphResourceIdForSlot(AVERAGE_SLOT_PREVIOUS_LIGHT), previous[0]);
		graph->setRenderGraphResourceTexture(m_averageNode->getRenderGraphResourceIdForSlot(AVERAGE_SLOT_PREVIOUS_HISTORY), previous[1]);
	}

	JobHandle ReflectionStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ReflectionStage::update(const UpdateData& data)
	{
		m_runs = m_hasFullTextures && m_giData->isRunning();
		m_tracesRays = false;
		if (!m_hasFullTextures)
		{
			return {};
		}
		const bool statsAreDue = m_statsFence == InvalidFenceHandle && getRenderer()->getFrameIndex() - m_lastStatsFrame >= STATS_INTERVAL_IN_FRAMES;
		m_tracePushConstants.maxRoughness = m_maxRoughnessVar.get();
		m_tracePushConstants.thickness = m_thicknessVar.get();
		m_tracePushConstants.raySpacing = m_raySpacing;
		m_tracePushConstants.countsStats = m_logStatsVar.get() != 0 && statsAreDue && m_runs;
		m_tracePushConstants.tracesScreen = m_giData->usesScreenTracedReflections();
		m_tracePushConstants.tracesRays = m_hasRayList;
		m_raysPushConstants.maxRoughness = m_maxRoughnessVar.get();
		m_raysPushConstants.raySpacing = m_raySpacing;
		m_raysPushConstants.countsStats = m_tracePushConstants.countsStats;
		m_resolvePushConstants.maxRoughness = m_maxRoughnessVar.get();
		m_resolvePushConstants.raySpacing = m_raySpacing;
		m_resolvePushConstants.reusesRays = m_reuseRaysVar.get() != 0;
		m_averagePushConstants.history = m_isAverageValid && m_giData->hasHistory() ? m_historyVar.get() : REFLECTION_HISTORY_OFF;
		m_averagePushConstants.drawsView = m_hasHistoryView;

		RenderGraph* graph = getGraph();
		if (m_runs)
		{
			m_currentAverage = 1 - m_currentAverage;
			bindAverages();
			m_pyramidBuilder.update(graph->getTextureViewFromNodeSlot(m_depthNode->getSortedIndex(), DEPTH_SLOT_DEPTH), uvec2(m_renderWidth, m_renderHeight), m_pyramid, m_pyramidCounter);
			updateTracePass();
			updateResolvePass();
			updateAveragePass();
			m_isAverageValid = true;
		}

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
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		TextureViewHandle rayLight = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_RAY_LIGHT);
		TextureViewHandle rays = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_RAYS);
		TextureViewHandle hitDisplacement = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_HIT_DISPLACEMENT);
		TextureViewHandle displacement = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_DISPLACEMENT);
		BufferViewHandle stats = getRawView(gfx, m_statsBuffer);
		BufferViewHandle rayList = getRawView(gfx, m_rayList);
		BufferViewHandle rayCounts = getRawView(gfx, m_rayCounts);
		TextureViewHandle pyramid = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_PYRAMID);
		TextureViewHandle litColor = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_LIT_COLOR);
		TextureViewHandle shadingInfo = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_SHADING_INFO);
		TextureViewHandle surfaces = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_SURFACES);
		TextureViewHandle giLight = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_GI_LIGHT);
		TextureViewHandle giDirection = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_GI_DIRECTION);
		TextureViewHandle environment = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_ENVIRONMENT);
		TextureViewHandle fineEnvironment = graph->getTextureViewFromNodeSlot(nodeIndex, TRACE_SLOT_FINE_ENVIRONMENT);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{5, 0, 1, DescriptorPtr(&shadingInfo)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{72, 0, 1, DescriptorPtr(&giLight)},
			{73, 0, 1, DescriptorPtr(&giDirection)},
			{83, 0, 1, DescriptorPtr(&environment)},
			{85, 0, 1, DescriptorPtr(&fineEnvironment)},
			{99, 0, 1, DescriptorPtr(&surfaces)},
			{105, 0, 1, DescriptorPtr(&displacement)},
			{109, 0, 1, DescriptorPtr(&pyramid)},
			{110, 0, 1, DescriptorPtr(&litColor)},
			{114, 0, 1, DescriptorPtr(&stats)},
			{115, 0, 1, DescriptorPtr(&rayLight)},
			{117, 0, 1, DescriptorPtr(&rays)},
			{119, 0, 1, DescriptorPtr(&hitDisplacement)},
			{129, 0, 1, DescriptorPtr(&rayList)},
			{130, 0, 1, DescriptorPtr(&rayCounts)}
		};
		m_tracePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_tracePass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
	}

	void ReflectionStage::beforeExecute(const ExecuteData& data)
	{
		//only known once the pipelines are recorded. Without objects no pixel has sent a ray
		const TopLevelAccelerationStructureHandle scene = getRenderer()->getSceneGpuData()->getTopLevelAccelerationStructure();
		m_tracesRays = m_runs && m_hasRayList && scene != YAPT_NULL_HANDLE;
		if (m_tracesRays)
		{
			updateRayPasses(scene);
		}
	}

	void ReflectionStage::updateRayPasses(TopLevelAccelerationStructureHandle scene)
	{
		RenderGraph* graph = getGraph();
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		const size_t nodeIndex = m_raysNode->getSortedIndex();
		BufferViewHandle rayList = getRawView(gfx, m_rayList);
		BufferViewHandle rayCounts = getRawView(gfx, m_rayCounts);
		BufferViewHandle rayArguments = getRawView(gfx, m_rayArguments);
		{
			DescriptorSetUpdate updates[] = {
				{130, 0, 1, DescriptorPtr(&rayCounts)},
				{131, 0, 1, DescriptorPtr(&rayArguments)}
			};
			m_countPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}

		BufferViewHandle cache[WorldCacheStage::CACHE_BUFFER_COUNT];
		for (size_t i = 0; i < WorldCacheStage::CACHE_BUFFER_COUNT; ++i)
		{
			cache[i] = WorldCacheStage::getBufferView(gfx, (WorldCacheStage::CacheBuffer)i, graph->getBufferFromNodeSlot(nodeIndex, RAYS_SLOT_CACHE + i));
		}
		TextureViewHandle rayLight = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_RAY_LIGHT);
		TextureViewHandle rays = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_RAYS);
		TextureViewHandle hitDisplacement = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_HIT_DISPLACEMENT);
		TextureViewHandle visibility = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_VISIBILITY);
		TextureViewHandle litColor = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_LIT_COLOR);
		TextureViewHandle shadingInfo = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_SHADING_INFO);
		TextureViewHandle surfaces = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_SURFACES);
		TextureViewHandle giLight = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_GI_LIGHT);
		TextureViewHandle giDirection = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_GI_DIRECTION);
		TextureViewHandle environment = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_ENVIRONMENT);
		TextureViewHandle fineEnvironment = graph->getTextureViewFromNodeSlot(nodeIndex, RAYS_SLOT_FINE_ENVIRONMENT);
		BufferViewHandle stats = getRawView(gfx, m_statsBuffer);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewHandle instanceMotion = m_sceneResources->getInstanceMotion().getInstanceWordsView();
		BufferViewHandle objectMotion = m_sceneResources->getInstanceMotion().getObjectRecordsView();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{5, 0, 1, DescriptorPtr(&shadingInfo)},
			{6, 0, 1, DescriptorPtr(&materialEntries)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{65, 0, 1, DescriptorPtr(&instanceMotion)},
			{66, 0, 1, DescriptorPtr(&objectMotion)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{72, 0, 1, DescriptorPtr(&giLight)},
			{73, 0, 1, DescriptorPtr(&giDirection)},
			{78, 0, 1, DescriptorPtr(&scene)},
			{83, 0, 1, DescriptorPtr(&environment)},
			{85, 0, 1, DescriptorPtr(&fineEnvironment)},
			{86, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_KEYS])},
			{87, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUEST_FRAMES])},
			{88, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_CELLS])},
			{89, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_STATE])},
			{90, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUESTS])},
			{99, 0, 1, DescriptorPtr(&surfaces)},
			{110, 0, 1, DescriptorPtr(&litColor)},
			{114, 0, 1, DescriptorPtr(&stats)},
			{115, 0, 1, DescriptorPtr(&rayLight)},
			{117, 0, 1, DescriptorPtr(&rays)},
			{119, 0, 1, DescriptorPtr(&hitDisplacement)},
			{129, 0, 1, DescriptorPtr(&rayList)},
			{130, 0, 1, DescriptorPtr(&rayCounts)}
		};
		m_raysPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_raysPass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_raysPass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
	}

	void ReflectionStage::updateResolvePass()
	{
		RenderGraph* graph = getGraph();
		const size_t nodeIndex = m_resolveNode->getSortedIndex();
		TextureViewHandle light = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_LIGHT);
		TextureViewHandle reflectedPoint = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_REFLECTED_POINT);
		TextureViewHandle hitDisplacement = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_HIT_DISPLACEMENT);
		TextureViewHandle rayLight = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_RAY_LIGHT);
		TextureViewHandle rays = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_RAYS);
		TextureViewHandle shadingInfo = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_SHADING_INFO);
		TextureViewHandle surfaces = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_SURFACES);
		TextureViewHandle giLight = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_GI_LIGHT);
		TextureViewHandle giDirection = graph->getTextureViewFromNodeSlot(nodeIndex, RESOLVE_SLOT_GI_DIRECTION);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{5, 0, 1, DescriptorPtr(&shadingInfo)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{72, 0, 1, DescriptorPtr(&giLight)},
			{73, 0, 1, DescriptorPtr(&giDirection)},
			{99, 0, 1, DescriptorPtr(&surfaces)},
			{111, 0, 1, DescriptorPtr(&light)},
			{116, 0, 1, DescriptorPtr(&rayLight)},
			{118, 0, 1, DescriptorPtr(&rays)},
			{120, 0, 1, DescriptorPtr(&hitDisplacement)},
			{121, 0, 1, DescriptorPtr(&reflectedPoint)}
		};
		m_resolvePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
	}

	void ReflectionStage::updateAveragePass()
	{
		RenderGraph* graph = getGraph();
		const size_t nodeIndex = m_averageNode->getSortedIndex();
		TextureViewHandle light = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_LIGHT);
		TextureViewHandle history = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_HISTORY);
		TextureViewHandle view = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_VIEW);
		TextureViewHandle newLight = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_NEW_LIGHT);
		TextureViewHandle reflectedPoint = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_REFLECTED_POINT);
		TextureViewHandle shadingInfo = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_SHADING_INFO);
		TextureViewHandle surfaces = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_SURFACES);
		TextureViewHandle previousSurfaces = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_PREVIOUS_SURFACES);
		TextureViewHandle displacement = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_DISPLACEMENT);
		TextureViewHandle previousLight = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_PREVIOUS_LIGHT);
		TextureViewHandle previousHistory = graph->getTextureViewFromNodeSlot(nodeIndex, AVERAGE_SLOT_PREVIOUS_HISTORY);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{5, 0, 1, DescriptorPtr(&shadingInfo)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{99, 0, 1, DescriptorPtr(&surfaces)},
			{105, 0, 1, DescriptorPtr(&displacement)},
			{107, 0, 1, DescriptorPtr(&previousSurfaces)},
			{113, 0, 1, DescriptorPtr(&newLight)},
			{122, 0, 1, DescriptorPtr(&reflectedPoint)},
			{123, 0, 1, DescriptorPtr(&light)},
			{124, 0, 1, DescriptorPtr(&previousLight)},
			{125, 0, 1, DescriptorPtr(&history)},
			{126, 0, 1, DescriptorPtr(&previousHistory)},
			{127, 0, 1, DescriptorPtr(&view)}
		};
		m_averagePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
	}

	void ReflectionStage::dispatch(PostProcessComputePassUtility& pass, const void* pushConstants, uint32_t sizeInBytes, uint32_t pixelsPerThread, const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_runs)
		{
			return;
		}
		pass.bindForDispatch(execContext.cmdBuffer);
		pass.pushConstants(execContext.cmdBuffer, pushConstants, sizeInBytes);
		const uvec2 groupCount = getGroupCount((uvec2(m_renderWidth, m_renderHeight) + uvec2(pixelsPerThread - 1)) / uvec2(pixelsPerThread));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, groupCount.x, groupCount.y, 1);
	}

	void ReflectionStage::executeRays(const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_tracesRays)
		{
			return;
		}
		m_raysPass.bindForDispatch(execContext.cmdBuffer);
		m_raysPass.pushConstants(execContext.cmdBuffer, &m_raysPushConstants, sizeof(m_raysPushConstants));
		Gfx::dispatchIndirect(getRenderer()->getGfxHandle(), execContext.cmdBuffer, m_rayArguments, 0);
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
		if (m_hasRayList)
		{
			const uint32_t tracedRays = counts[REFLECTION_STATS_RAYS_SCREEN] + counts[REFLECTION_STATS_RAYS_CACHE] + counts[REFLECTION_STATS_RAYS_UNKNOWN] + counts[REFLECTION_STATS_RAYS_SKY];
			const float tracedPercent = 100.f / glm::max(tracedRays, 1u);
			YAPT_LOG_DEBUG("Realtime reflections: %u rays were ray traced, %.1f %% hit what the camera sees, %.1f %% took their light from the world cache, %.1f %% found none there, %.1f %% hit the sky", tracedRays,
				tracedPercent * counts[REFLECTION_STATS_RAYS_SCREEN], tracedPercent * counts[REFLECTION_STATS_RAYS_CACHE], tracedPercent * counts[REFLECTION_STATS_RAYS_UNKNOWN],
				tracedPercent * counts[REFLECTION_STATS_RAYS_SKY]);
		}
	}

	RenderStageConnection ReflectionStage::getOutputConnection(size_t id)
	{
		if (id >= REFLECTION_STAGE_CONNECTION_REQUESTED_CACHE && id < REFLECTION_STAGE_CONNECTION_REQUESTED_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT)
		{
			return { m_raysNode, RAYS_SLOT_CACHE + id - REFLECTION_STAGE_CONNECTION_REQUESTED_CACHE };
		}
		RenderStageConnection conn = {};
		switch (id)
		{
		case REFLECTION_STAGE_CONNECTION_COLOR:
			conn = { m_addNode, ADD_SLOT_COLOR };
			break;
		case REFLECTION_STAGE_CONNECTION_REFLECTION:
			conn = { m_averageNode, AVERAGE_SLOT_LIGHT };
			break;
		case REFLECTION_STAGE_CONNECTION_RAY_LIGHT:
			conn = { m_raysNode, RAYS_SLOT_RAY_LIGHT };
			break;
		case REFLECTION_STAGE_CONNECTION_HISTORY_VIEW:
			conn = { m_averageNode, AVERAGE_SLOT_VIEW };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void ReflectionStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		if (id >= REFLECTION_STAGE_CONNECTION_CACHE && id < REFLECTION_STAGE_CONNECTION_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_CACHE + id - REFLECTION_STAGE_CONNECTION_CACHE);
			return;
		}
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
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_SHADING_INFO);
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, RESOLVE_SLOT_SHADING_INFO);
			getGraph()->createEdge(connection.node, connection.slot, m_averageNode, AVERAGE_SLOT_SHADING_INFO);
			getGraph()->createEdge(connection.node, connection.slot, m_addNode, ADD_SLOT_SHADING_INFO);
			break;
		case REFLECTION_STAGE_CONNECTION_SURFACES:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_SURFACES);
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_SURFACES);
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, RESOLVE_SLOT_SURFACES);
			getGraph()->createEdge(connection.node, connection.slot, m_averageNode, AVERAGE_SLOT_SURFACES);
			break;
		case REFLECTION_STAGE_CONNECTION_PREVIOUS_SURFACES:
			getGraph()->createEdge(connection.node, connection.slot, m_averageNode, AVERAGE_SLOT_PREVIOUS_SURFACES);
			break;
		case REFLECTION_STAGE_CONNECTION_DISPLACEMENT:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_DISPLACEMENT);
			getGraph()->createEdge(connection.node, connection.slot, m_averageNode, AVERAGE_SLOT_DISPLACEMENT);
			break;
		case REFLECTION_STAGE_CONNECTION_GI_LIGHT:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_GI_LIGHT);
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_GI_LIGHT);
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, RESOLVE_SLOT_GI_LIGHT);
			break;
		case REFLECTION_STAGE_CONNECTION_GI_DIRECTION:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_GI_DIRECTION);
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_GI_DIRECTION);
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, RESOLVE_SLOT_GI_DIRECTION);
			break;
		case REFLECTION_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_VISIBILITY);
			break;
		case REFLECTION_STAGE_CONNECTION_ENVIRONMENT:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_ENVIRONMENT);
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_ENVIRONMENT);
			break;
		case REFLECTION_STAGE_CONNECTION_FINE_ENVIRONMENT:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_FINE_ENVIRONMENT);
			getGraph()->createEdge(connection.node, connection.slot, m_raysNode, RAYS_SLOT_FINE_ENVIRONMENT);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
