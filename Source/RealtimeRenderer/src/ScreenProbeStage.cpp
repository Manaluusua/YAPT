#include <RealtimeRenderer/ScreenProbeStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	namespace
	{
		enum TraceSlots { TRACE_SLOT_CACHE, TRACE_SLOT_PROBES = TRACE_SLOT_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT, TRACE_SLOT_RECORDS, TRACE_SLOT_VISIBILITY, TRACE_SLOT_ENVIRONMENT };
		enum ResolveSlots { RESOLVE_SLOT_CELLS, RESOLVE_SLOT_PROBES, RESOLVE_SLOT_LIGHT, RESOLVE_SLOT_RECORDS };
		enum FilterSlots { FILTER_SLOT_PROBES, FILTER_SLOT_LIGHT, FILTER_SLOT_PIXEL_LIGHT };
		enum ListSlots { LIST_SLOT_PROBES, LIST_SLOT_LISTS };

		//0: raw
		const size_t BUFFER_STRIDES[] = { GI_PROBE_SIZE_IN_BYTES, GI_PROBE_LIGHT_SIZE_IN_BYTES, GI_PROBE_PIXEL_LIGHT_SIZE_IN_BYTES, 0, GI_PROBE_RECORD_SIZE_IN_BYTES };
		const char* const BUFFER_NAMES[] = { "GI Probes", "GI Probe Light", "GI Probe Pixel Light", "GI Probe Lists", "GI Probe Records" };
		static_assert(countOf(BUFFER_STRIDES) == ScreenProbeStage::PROBE_BUFFER_COUNT && countOf(BUFFER_NAMES) == ScreenProbeStage::PROBE_BUFFER_COUNT, "every buffer needs a stride and a name");

		//keep in sync with realtime/gi/probeTrace.comp
		struct ProbeTracePushConstants
		{
			uint32_t resets;
		};

		RenderGraphBufferSlotDefinition storage(AccessFlags access)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, access, SHADERSTAGE_COMPUTE);
		}

		uint32_t divideRoundingUp(uint32_t value, uint32_t divisor)
		{
			return (value + divisor - 1) / divisor;
		}
	}

	ScreenProbeStage::ScreenProbeStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_lightData(lightData),
		m_giData(giData),
		m_traceNode(nullptr),
		m_resolveNode(nullptr),
		m_filterNode(nullptr),
		m_listNode(nullptr),
		m_spacing(0),
		m_blocksX(0),
		m_blocksY(0),
		m_listEntryCount(0),
		m_startsAgain(true),
		m_runs(false)
	{
		for (BufferHandle& buffer : m_buffers)
		{
			buffer = YAPT_NULL_HANDLE;
		}
	}

	ScreenProbeStage::~ScreenProbeStage()
	{

	}

	BufferViewHandle ScreenProbeStage::getBufferView(GfxApiHandle gfx, ProbeBuffer type, BufferHandle buffer)
	{
		BufferViewDesc desc;
		if (BUFFER_STRIDES[type] == 0)
		{
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		}
		else
		{
			desc.structureStrideInBytes = BUFFER_STRIDES[type];
		}
		return Gfx::getBufferView(gfx, buffer, desc);
	}

	void ScreenProbeStage::initialize(const InitializeData& data)
	{
		if (!m_giData->isSupported())
		{
			return;
		}
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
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
		m_tracePass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIProbeTrace"), samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_tracePass.createPipelineState();

		PostProcessComputePassUtility* passes[] = { &m_resolvePass, &m_filterPass, &m_listPass };
		const char* const pipelines[] = { "realtimeGIProbeResolve", "realtimeGIProbeFilter", "realtimeGIProbeList" };
		for (size_t i = 0; i < (size_t)countOf(passes); ++i)
		{
			passes[i]->init(getRenderer(), shaders->getShaderPipeline(pipelines[i]));
			passes[i]->createPipelineState();
		}
	}

	void ScreenProbeStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		m_spacing = m_giData->usesProbes() ? m_giData->getProbeSpacing() : 0;

		const RenderGraphNodeSlotDefinition cache = { WorldCacheStage::getBufferSlotDefinition() };
		const RenderGraphNodeSlotDefinition sampledTexture = { RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1) };
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache, storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_WRITE), sampledTexture, sampledTexture };
			m_traceNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ScreenProbeStage*>(usrData)->trace(execContext);
				}, this, "giTraceProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ) };
			m_resolveNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_resolvePass.dispatch(execContext.cmdBuffer, divideRoundingUp(stage->m_blocksX, GI_GROUP_SIZE), divideRoundingUp(stage->m_blocksY, GI_GROUP_SIZE), 1);
					}
				}, this, "giResolveProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE) };
			m_filterNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_filterPass.dispatch(execContext.cmdBuffer, divideRoundingUp(stage->m_blocksX, GI_GROUP_SIZE), divideRoundingUp(stage->m_blocksY, GI_GROUP_SIZE), 1);
					}
				}, this, "giFilterProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ_WRITE) };
			m_listNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_listPass.dispatch(execContext.cmdBuffer, divideRoundingUp(stage->m_listEntryCount, GI_PROBE_LIST_GROUP_SIZE), 1, 1);
					}
				}, this, "giProbePyramid");
		}

		graph->createEdge(m_traceNode, TRACE_SLOT_PROBES, m_resolveNode, RESOLVE_SLOT_PROBES);
		graph->createEdge(m_traceNode, TRACE_SLOT_RECORDS, m_resolveNode, RESOLVE_SLOT_RECORDS);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_PROBES, m_filterNode, FILTER_SLOT_PROBES);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_LIGHT, m_filterNode, FILTER_SLOT_LIGHT);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_PROBES, m_listNode, LIST_SLOT_PROBES);
		//carry over to the next frame, or to frames in which nothing runs
		graph->markSlotUsedAfterGraph(m_resolveNode, RESOLVE_SLOT_PROBES);
		graph->markSlotUsedAfterGraph(m_resolveNode, RESOLVE_SLOT_LIGHT);
		graph->markSlotUsedAfterGraph(m_filterNode, FILTER_SLOT_PIXEL_LIGHT);
		graph->markSlotUsedAfterGraph(m_listNode, LIST_SLOT_LISTS);
	}

	bool ScreenProbeStage::needsRecompile()
	{
		return m_spacing != (m_giData->usesProbes() ? m_giData->getProbeSpacing() : 0);
	}

	void ScreenProbeStage::shutdown()
	{
		if (m_giData->isSupported())
		{
			for (PostProcessComputePassUtility* pass : { &m_tracePass, &m_resolvePass, &m_filterPass, &m_listPass })
			{
				pass->deinit();
			}
		}
	}

	void ScreenProbeStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		//a single tile without probes
		const uint32_t spacing = m_spacing > 0 ? m_spacing : glm::max(data.newRenderResolutionWidth, data.newRenderResolutionHeight);
		const uint32_t tilesX = divideRoundingUp(data.newRenderResolutionWidth, spacing);
		const uint32_t tilesY = divideRoundingUp(data.newRenderResolutionHeight, spacing);
		m_blocksX = divideRoundingUp(tilesX, GI_PROBE_BLOCK_SIZE);
		m_blocksY = divideRoundingUp(tilesY, GI_PROBE_BLOCK_SIZE);
		//getProbeBlockIndex
		m_listEntryCount = 0;
		for (uint32_t level = 0; level < GI_PROBE_LEVELS; ++level)
		{
			m_listEntryCount += divideRoundingUp(tilesX, 1u << level) * divideRoundingUp(tilesY, 1u << level);
		}

		const size_t tileCount = size_t(tilesX) * tilesY;
		size_t sizes[PROBE_BUFFER_COUNT];
		sizes[PROBE_BUFFER_PROBES] = tileCount * GI_PROBE_SIZE_IN_BYTES;
		sizes[PROBE_BUFFER_LIGHT] = tileCount * GI_PROBE_LIGHT_SIZE_IN_BYTES;
		sizes[PROBE_BUFFER_PIXEL_LIGHT] = tileCount * GI_PROBE_PIXEL_LIGHT_SIZE_IN_BYTES;
		sizes[PROBE_BUFFER_LISTS] = m_listEntryCount * sizeof(uint32_t);
		sizes[PROBE_BUFFER_RECORDS] = size_t(m_blocksX) * m_blocksY * GI_PROBE_RECORDS * GI_PROBE_RECORD_SIZE_IN_BYTES;

		const RenderGraphResourceId ids[] =
		{
			m_traceNode->getRenderGraphResourceIdForSlot(TRACE_SLOT_PROBES),
			m_resolveNode->getRenderGraphResourceIdForSlot(RESOLVE_SLOT_LIGHT),
			m_filterNode->getRenderGraphResourceIdForSlot(FILTER_SLOT_PIXEL_LIGHT),
			m_listNode->getRenderGraphResourceIdForSlot(LIST_SLOT_LISTS),
			m_traceNode->getRenderGraphResourceIdForSlot(TRACE_SLOT_RECORDS)
		};
		for (size_t i = 0; i < PROBE_BUFFER_COUNT; ++i)
		{
			const BufferHandle previous = m_buffers[i];
			m_buffers[i] = data.resolutionDependantResourcesPool->requestBuffer(BufferDesc(getGraph()->getRenderGraphResourceDescription(ids[i]).resourceUsage, sizes[i]), BUFFER_NAMES[i]);
			m_startsAgain = m_startsAgain || m_buffers[i] != previous;
			getGraph()->setRenderGraphResourceBuffer(ids[i], m_buffers[i]);
		}
	}

	JobHandle ScreenProbeStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ScreenProbeStage::update(const UpdateData& data)
	{
		m_startsAgain = m_startsAgain || m_giData->hasChanged();
		return {};
	}

	void ScreenProbeStage::beforeExecute(const ExecuteData& data)
	{
		//only known once the pipelines are recorded
		const TopLevelAccelerationStructureHandle scene = getRenderer()->getSceneGpuData()->getTopLevelAccelerationStructure();
		m_runs = m_spacing > 0 && m_giData->isRunning() && scene != YAPT_NULL_HANDLE;
		if (m_runs)
		{
			updateDescriptors(scene);
		}
	}

	void ScreenProbeStage::updateDescriptors(TopLevelAccelerationStructureHandle scene)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BufferViewHandle probeBuffers[PROBE_BUFFER_COUNT];
		for (size_t i = 0; i < PROBE_BUFFER_COUNT; ++i)
		{
			probeBuffers[i] = getBufferView(gfx, (ProbeBuffer)i, m_buffers[i]);
		}
		BufferViewHandle cache[WorldCacheStage::CACHE_BUFFER_COUNT];
		const size_t traceIndex = m_traceNode->getSortedIndex();
		for (size_t i = 0; i < WorldCacheStage::CACHE_BUFFER_COUNT; ++i)
		{
			cache[i] = WorldCacheStage::getBufferView(gfx, (WorldCacheStage::CacheBuffer)i, getGraph()->getBufferFromNodeSlot(traceIndex, TRACE_SLOT_CACHE + i));
		}
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(traceIndex, TRACE_SLOT_VISIBILITY);
		TextureViewHandle environment = getGraph()->getTextureViewFromNodeSlot(traceIndex, TRACE_SLOT_ENVIRONMENT);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle lights = m_lightData->getLightsView();
		BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		BufferViewHandle lightNodes = m_giData->getLightTree().getNodesView();
		BufferViewHandle lightIndices = m_giData->getLightTree().getIndicesView();
		//a pass ignores what its shader doesn't use
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{5, 0, 1, DescriptorPtr(&lights)},
			{6, 0, 1, DescriptorPtr(&materialEntries)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{78, 0, 1, DescriptorPtr(&scene)},
			{81, 0, 1, DescriptorPtr(&lightNodes)},
			{82, 0, 1, DescriptorPtr(&lightIndices)},
			{83, 0, 1, DescriptorPtr(&environment)},
			{86, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_KEYS])},
			{87, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUEST_FRAMES])},
			{88, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_CELLS])},
			{89, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_STATE])},
			{90, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUESTS])},
			{94, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_PROBES])},
			{95, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_LIGHT])},
			{96, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_RECORDS])},
			{97, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_PIXEL_LIGHT])},
			{98, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_LISTS])}
		};
		for (PostProcessComputePassUtility* pass : { &m_tracePass, &m_resolvePass, &m_filterPass, &m_listPass })
		{
			pass->reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		m_tracePass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_tracePass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
	}

	void ScreenProbeStage::trace(const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_runs)
		{
			return;
		}
		ProbeTracePushConstants constants;
		constants.resets = m_startsAgain ? 1 : 0;
		m_startsAgain = false;
		m_tracePass.bindForDispatch(execContext.cmdBuffer);
		m_tracePass.pushConstants(execContext.cmdBuffer, &constants, sizeof(constants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, m_blocksX, m_blocksY, 1);
	}

	RenderStageConnection ScreenProbeStage::getOutputConnection(size_t id)
	{
		if (id >= SCREENPROBE_STAGE_CONNECTION_REQUESTED_CACHE && id < SCREENPROBE_STAGE_CONNECTION_REQUESTED_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT)
		{
			return { m_traceNode, TRACE_SLOT_CACHE + id - SCREENPROBE_STAGE_CONNECTION_REQUESTED_CACHE };
		}
		switch (id)
		{
		case SCREENPROBE_STAGE_CONNECTION_PROBES:
			return { m_resolveNode, RESOLVE_SLOT_PROBES };
		case SCREENPROBE_STAGE_CONNECTION_PIXEL_LIGHT:
			return { m_filterNode, FILTER_SLOT_PIXEL_LIGHT };
		case SCREENPROBE_STAGE_CONNECTION_LISTS:
			return { m_listNode, LIST_SLOT_LISTS };
		case SCREENPROBE_STAGE_CONNECTION_READ_CELLS:
			return { m_resolveNode, RESOLVE_SLOT_CELLS };
		default:
			assert(false && "Stage connection id not recognized");
		}
		return {};
	}

	void ScreenProbeStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		if (id >= SCREENPROBE_STAGE_CONNECTION_CACHE && id < SCREENPROBE_STAGE_CONNECTION_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_CACHE + id - SCREENPROBE_STAGE_CONNECTION_CACHE);
			return;
		}
		switch (id)
		{
		case SCREENPROBE_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_VISIBILITY);
			break;
		case SCREENPROBE_STAGE_CONNECTION_ENVIRONMENT:
			getGraph()->createEdge(connection.node, connection.slot, m_traceNode, TRACE_SLOT_ENVIRONMENT);
			break;
		case SCREENPROBE_STAGE_CONNECTION_UPDATED_CELLS:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, RESOLVE_SLOT_CELLS);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
