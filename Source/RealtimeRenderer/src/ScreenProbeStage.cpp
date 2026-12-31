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
		enum ReprojectSlots
		{
			REPROJECT_SLOT_SET,
			REPROJECT_SLOT_PREVIOUS_SET = REPROJECT_SLOT_SET + ScreenProbeStage::PROBE_BUFFERS_PER_SET,
			REPROJECT_SLOT_UPDATES = REPROJECT_SLOT_PREVIOUS_SET + ScreenProbeStage::PROBE_BUFFERS_PER_SET,
			REPROJECT_SLOT_VISIBILITY,
			REPROJECT_SLOT_DEPTH,
			REPROJECT_SLOT_SURFACES,
			REPROJECT_SLOT_DISPLACEMENT
		};
		enum RequestSlots { REQUEST_SLOT_PROBES, REQUEST_SLOT_UPDATES, REQUEST_SLOT_VISIBILITY, REQUEST_SLOT_SURFACES };
		enum CountSlots { COUNT_SLOT_UPDATES, COUNT_SLOT_ARGUMENTS };
		enum TraceSlots
		{
			TRACE_SLOT_CACHE,
			TRACE_SLOT_PROBES = TRACE_SLOT_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT,
			TRACE_SLOT_RECORDS,
			TRACE_SLOT_UPDATES,
			TRACE_SLOT_ARGUMENTS,
			TRACE_SLOT_ENVIRONMENT
		};
		enum ResolveSlots { RESOLVE_SLOT_CELLS, RESOLVE_SLOT_PROBES, RESOLVE_SLOT_LIGHT, RESOLVE_SLOT_RECORDS, RESOLVE_SLOT_UPDATES, RESOLVE_SLOT_ARGUMENTS };
		enum FilterSlots { FILTER_SLOT_PROBES, FILTER_SLOT_LIGHT, FILTER_SLOT_PIXEL_LIGHT, FILTER_SLOT_UPDATES, FILTER_SLOT_ARGUMENTS };
		enum ListSlots { LIST_SLOT_PROBES, LIST_SLOT_LISTS };

		//0: raw
		const size_t BUFFER_STRIDES[] = { GI_PROBE_SIZE_IN_BYTES, GI_PROBE_LIGHT_SIZE_IN_BYTES, GI_PROBE_PIXEL_LIGHT_SIZE_IN_BYTES, 0, GI_PROBE_RECORD_SIZE_IN_BYTES, 0, 0 };
		const char* const SET_BUFFER_NAMES[2][ScreenProbeStage::PROBE_BUFFERS_PER_SET] =
		{
			{ "GI Probes 0", "GI Probe Light 0", "GI Probe Pixel Light 0" },
			{ "GI Probes 1", "GI Probe Light 1", "GI Probe Pixel Light 1" }
		};
		const char* const BUFFER_NAMES[] = { nullptr, nullptr, nullptr, "GI Probe Lists", "GI Probe Records", "GI Probe Updates", "GI Probe Update Args" };
		static_assert(countOf(BUFFER_STRIDES) == ScreenProbeStage::PROBE_BUFFER_COUNT && countOf(BUFFER_NAMES) == ScreenProbeStage::PROBE_BUFFER_COUNT, "every buffer needs a stride and a name");
		static_assert(GI_PROBE_ARGUMENTS_PER_THREAD_IN_BYTES == sizeof(DispatchIndirectArguments) && GI_PROBE_ARGUMENTS_SIZE_IN_BYTES == 2 * sizeof(DispatchIndirectArguments), "the shader writes two of them");

		//keep in sync with realtime/gi/probeReproject.comp
		struct ProbeReprojectPushConstants
		{
			uint32_t startsAgain;
		};

		const RenderGraphBufferSlotDefinition INDIRECT_ARGUMENTS(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE);
		const RenderGraphTextureSlotDefinition SAMPLED_TEXTURE(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1);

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
		m_reprojectNode(nullptr),
		m_requestNode(nullptr),
		m_countNode(nullptr),
		m_traceNode(nullptr),
		m_resolveNode(nullptr),
		m_filterNode(nullptr),
		m_listNode(nullptr),
		m_sets{},
		m_currentSet(0),
		m_spacing(0),
		m_tilesX(0),
		m_tilesY(0),
		m_listEntryCount(0),
		m_startsAgain(true),
		m_runs(false),
		m_reprojects(false),
		m_clears(false)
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
		m_reprojectPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIProbeReproject"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_reprojectPass.createPipelineState();
		m_requestPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIProbeRequest"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_requestPass.createPipelineState();

		PostProcessComputePassUtility* passes[] = { &m_countPass, &m_resolvePass, &m_filterPass, &m_listPass };
		const char* const pipelines[] = { "realtimeGIProbeCount", "realtimeGIProbeResolve", "realtimeGIProbeFilter", "realtimeGIProbeList" };
		for (size_t i = 0; i < (size_t)countOf(passes); ++i)
		{
			passes[i]->init(getRenderer(), shaders->getShaderPipeline(pipelines[i]));
			passes[i]->createPipelineState();
		}
	}

	void ScreenProbeStage::createNodes()
	{
		m_spacing = m_giData->usesProbes() ? m_giData->getProbeSpacing() : 0;
		createNodesForPlacement();
		createNodesForLight();

		RenderGraph* graph = getGraph();
		graph->createEdge(m_reprojectNode, REPROJECT_SLOT_SET + PROBE_BUFFER_PROBES, m_requestNode, REQUEST_SLOT_PROBES);
		graph->createEdge(m_requestNode, REQUEST_SLOT_PROBES, m_traceNode, TRACE_SLOT_PROBES);
		graph->createEdge(m_traceNode, TRACE_SLOT_PROBES, m_resolveNode, RESOLVE_SLOT_PROBES);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_PROBES, m_filterNode, FILTER_SLOT_PROBES);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_PROBES, m_listNode, LIST_SLOT_PROBES);
		graph->createEdge(m_reprojectNode, REPROJECT_SLOT_SET + PROBE_BUFFER_LIGHT, m_resolveNode, RESOLVE_SLOT_LIGHT);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_LIGHT, m_filterNode, FILTER_SLOT_LIGHT);
		graph->createEdge(m_reprojectNode, REPROJECT_SLOT_SET + PROBE_BUFFER_PIXEL_LIGHT, m_filterNode, FILTER_SLOT_PIXEL_LIGHT);
		graph->createEdge(m_traceNode, TRACE_SLOT_RECORDS, m_resolveNode, RESOLVE_SLOT_RECORDS);
		graph->createEdge(m_reprojectNode, REPROJECT_SLOT_UPDATES, m_requestNode, REQUEST_SLOT_UPDATES);
		graph->createEdge(m_requestNode, REQUEST_SLOT_UPDATES, m_countNode, COUNT_SLOT_UPDATES);
		graph->createEdge(m_countNode, COUNT_SLOT_UPDATES, m_traceNode, TRACE_SLOT_UPDATES);
		graph->createEdge(m_countNode, COUNT_SLOT_UPDATES, m_resolveNode, RESOLVE_SLOT_UPDATES);
		graph->createEdge(m_countNode, COUNT_SLOT_UPDATES, m_filterNode, FILTER_SLOT_UPDATES);
		graph->createEdge(m_countNode, COUNT_SLOT_ARGUMENTS, m_traceNode, TRACE_SLOT_ARGUMENTS);
		graph->createEdge(m_countNode, COUNT_SLOT_ARGUMENTS, m_resolveNode, RESOLVE_SLOT_ARGUMENTS);
		graph->createEdge(m_countNode, COUNT_SLOT_ARGUMENTS, m_filterNode, FILTER_SLOT_ARGUMENTS);
		//carry over to the next frame, or to frames in which nothing runs
		graph->markSlotUsedAfterGraph(m_resolveNode, RESOLVE_SLOT_PROBES);
		graph->markSlotUsedAfterGraph(m_resolveNode, RESOLVE_SLOT_LIGHT);
		graph->markSlotUsedAfterGraph(m_filterNode, FILTER_SLOT_PIXEL_LIGHT);
		graph->markSlotUsedAfterGraph(m_listNode, LIST_SLOT_LISTS);
		graph->markSlotUsedAfterGraph(m_countNode, COUNT_SLOT_UPDATES);
	}

	void ScreenProbeStage::createNodesForPlacement()
	{
		RenderGraph* graph = getGraph();
		const RenderGraphNodeSlotDefinition reads = { storage(ACCESS_FLAGS_READ) };
		const RenderGraphNodeSlotDefinition readsAndWrites = { storage(ACCESS_FLAGS_READ_WRITE) };
		const RenderGraphNodeSlotDefinition texture = { SAMPLED_TEXTURE };
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { readsAndWrites, readsAndWrites, readsAndWrites, reads, reads, reads, readsAndWrites, texture, texture, texture, texture };
			m_reprojectNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ScreenProbeStage*>(usrData)->reproject(execContext);
				}, this, "giReprojectProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { readsAndWrites, readsAndWrites, texture, texture };
			m_requestNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_requestPass.dispatch(execContext.cmdBuffer, divideRoundingUp(stage->m_tilesX, GI_GROUP_SIZE), divideRoundingUp(stage->m_tilesY, GI_GROUP_SIZE), 1);
					}
				}, this, "giRequestProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { readsAndWrites, storage(ACCESS_FLAGS_WRITE) };
			m_countNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_countPass.dispatch(execContext.cmdBuffer, 1, 1, 1);
					}
				}, this, "giCountProbes");
		}
	}

	void ScreenProbeStage::createNodesForLight()
	{
		RenderGraph* graph = getGraph();
		const RenderGraphNodeSlotDefinition cache = { WorldCacheStage::getBufferSlotDefinition() };
		const RenderGraphNodeSlotDefinition reads = { storage(ACCESS_FLAGS_READ) };
		const RenderGraphNodeSlotDefinition readsAndWrites = { storage(ACCESS_FLAGS_READ_WRITE) };
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { cache, cache, cache, cache, cache, reads, storage(ACCESS_FLAGS_WRITE), reads, INDIRECT_ARGUMENTS, SAMPLED_TEXTURE };
			m_traceNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_tracePass.dispatchIndirect(execContext.cmdBuffer, stage->m_buffers[PROBE_BUFFER_ARGUMENTS], 0);
					}
				}, this, "giTraceProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { reads, readsAndWrites, readsAndWrites, reads, reads, INDIRECT_ARGUMENTS };
			m_resolveNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_resolvePass.dispatchIndirect(execContext.cmdBuffer, stage->m_buffers[PROBE_BUFFER_ARGUMENTS], GI_PROBE_ARGUMENTS_PER_THREAD_IN_BYTES);
					}
				}, this, "giResolveProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { reads, reads, readsAndWrites, reads, INDIRECT_ARGUMENTS };
			m_filterNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_filterPass.dispatchIndirect(execContext.cmdBuffer, stage->m_buffers[PROBE_BUFFER_ARGUMENTS], GI_PROBE_ARGUMENTS_PER_THREAD_IN_BYTES);
					}
				}, this, "giFilterProbes");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { reads, readsAndWrites };
			m_listNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ScreenProbeStage* stage = static_cast<ScreenProbeStage*>(usrData);
					if (stage->m_runs)
					{
						stage->m_listPass.dispatch(execContext.cmdBuffer, divideRoundingUp(stage->m_listEntryCount, GI_PROBE_LIST_GROUP_SIZE), 1, 1);
					}
				}, this, "giProbePyramid");
		}
	}

	bool ScreenProbeStage::needsRecompile()
	{
		return m_spacing != (m_giData->usesProbes() ? m_giData->getProbeSpacing() : 0);
	}

	void ScreenProbeStage::shutdown()
	{
		if (m_giData->isSupported())
		{
			for (PostProcessComputePassUtility* pass : { &m_reprojectPass, &m_requestPass, &m_countPass, &m_tracePass, &m_resolvePass, &m_filterPass, &m_listPass })
			{
				pass->deinit();
			}
		}
	}

	void ScreenProbeStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		//a single tile without probes
		const uint32_t spacing = m_spacing > 0 ? m_spacing : glm::max(data.newRenderResolutionWidth, data.newRenderResolutionHeight);
		m_tilesX = divideRoundingUp(data.newRenderResolutionWidth, spacing);
		m_tilesY = divideRoundingUp(data.newRenderResolutionHeight, spacing);
		//getProbeBlockIndex
		m_listEntryCount = 0;
		for (uint32_t level = 0; level < GI_PROBE_LEVELS; ++level)
		{
			m_listEntryCount += divideRoundingUp(m_tilesX, 1u << level) * divideRoundingUp(m_tilesY, 1u << level);
		}

		const size_t tileCount = size_t(m_tilesX) * m_tilesY;
		size_t sizes[PROBE_BUFFER_COUNT];
		sizes[PROBE_BUFFER_PROBES] = tileCount * GI_PROBE_SIZE_IN_BYTES;
		sizes[PROBE_BUFFER_LIGHT] = tileCount * GI_PROBE_LIGHT_SIZE_IN_BYTES;
		sizes[PROBE_BUFFER_PIXEL_LIGHT] = tileCount * GI_PROBE_PIXEL_LIGHT_SIZE_IN_BYTES;
		sizes[PROBE_BUFFER_LISTS] = m_listEntryCount * sizeof(uint32_t);
		//all tiles can get a new probe in the same frame
		sizes[PROBE_BUFFER_RECORDS] = tileCount * GI_PROBE_RECORDS * GI_PROBE_RECORD_SIZE_IN_BYTES;
		sizes[PROBE_BUFFER_UPDATES] = (GI_PROBE_UPDATES_HEADER + tileCount) * sizeof(uint32_t);
		sizes[PROBE_BUFFER_ARGUMENTS] = GI_PROBE_ARGUMENTS_SIZE_IN_BYTES;

		RenderGraph* graph = getGraph();
		const RenderGraphResourceId ids[] =
		{
			m_reprojectNode->getRenderGraphResourceIdForSlot(REPROJECT_SLOT_SET + PROBE_BUFFER_PROBES),
			m_reprojectNode->getRenderGraphResourceIdForSlot(REPROJECT_SLOT_SET + PROBE_BUFFER_LIGHT),
			m_reprojectNode->getRenderGraphResourceIdForSlot(REPROJECT_SLOT_SET + PROBE_BUFFER_PIXEL_LIGHT),
			m_listNode->getRenderGraphResourceIdForSlot(LIST_SLOT_LISTS),
			m_traceNode->getRenderGraphResourceIdForSlot(TRACE_SLOT_RECORDS),
			m_countNode->getRenderGraphResourceIdForSlot(COUNT_SLOT_UPDATES),
			m_countNode->getRenderGraphResourceIdForSlot(COUNT_SLOT_ARGUMENTS)
		};
		static_assert(countOf(ids) == PROBE_BUFFER_COUNT, "every buffer needs a slot");
		auto request = [&](size_t type, const char* name, BufferHandle& buffer)
			{
				const BufferHandle previous = buffer;
				buffer = data.resolutionDependantResourcesPool->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(ids[type]).resourceUsage, sizes[type]), name);
				m_startsAgain = m_startsAgain || buffer != previous;
			};
		for (size_t i = 0; i < PROBE_BUFFERS_PER_SET; ++i)
		{
			request(i, SET_BUFFER_NAMES[0][i], m_sets[0][i]);
			request(i, SET_BUFFER_NAMES[1][i], m_sets[1][i]);
		}
		for (size_t i = PROBE_BUFFERS_PER_SET; i < PROBE_BUFFER_COUNT; ++i)
		{
			request(i, BUFFER_NAMES[i], m_buffers[i]);
			graph->setRenderGraphResourceBuffer(ids[i], m_buffers[i]);
		}
		bindSets();
	}

	void ScreenProbeStage::bindSets()
	{
		for (size_t i = 0; i < PROBE_BUFFERS_PER_SET; ++i)
		{
			getGraph()->setRenderGraphResourceBuffer(m_reprojectNode->getRenderGraphResourceIdForSlot(REPROJECT_SLOT_SET + i), m_sets[m_currentSet][i]);
			getGraph()->setRenderGraphResourceBuffer(m_reprojectNode->getRenderGraphResourceIdForSlot(REPROJECT_SLOT_PREVIOUS_SET + i), m_sets[1 - m_currentSet][i]);
		}
	}

	JobHandle ScreenProbeStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ScreenProbeStage::update(const UpdateData& data)
	{
		m_startsAgain = m_startsAgain || !m_giData->hasHistory();
		m_reprojects = m_spacing > 0 && m_giData->isRunning() && (m_startsAgain || m_giData->haveVisibleSurfacesChanged());
		if (m_reprojects)
		{
			m_currentSet = 1 - m_currentSet;
			bindSets();
		}
		return {};
	}

	void ScreenProbeStage::beforeExecute(const ExecuteData& data)
	{
		//only known once the pipelines are recorded
		const TopLevelAccelerationStructureHandle scene = getRenderer()->getSceneGpuData()->getTopLevelAccelerationStructure();
		m_runs = m_spacing > 0 && m_giData->isRunning() && scene != YAPT_NULL_HANDLE;
		m_clears = m_startsAgain;
		if (m_runs)
		{
			m_startsAgain = false;
			updateDescriptors(scene);
		}
		else if (m_giData->hasChanged())
		{
			//the probes are where the surfaces were before this change
			m_startsAgain = true;
		}
	}

	void ScreenProbeStage::updateDescriptors(TopLevelAccelerationStructureHandle scene)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BufferViewHandle probeBuffers[PROBE_BUFFER_COUNT];
		BufferViewHandle previousSet[PROBE_BUFFERS_PER_SET];
		for (size_t i = 0; i < PROBE_BUFFER_COUNT; ++i)
		{
			probeBuffers[i] = getBufferView(gfx, (ProbeBuffer)i, i < PROBE_BUFFERS_PER_SET ? m_sets[m_currentSet][i] : m_buffers[i]);
		}
		for (size_t i = 0; i < PROBE_BUFFERS_PER_SET; ++i)
		{
			previousSet[i] = getBufferView(gfx, (ProbeBuffer)i, m_sets[1 - m_currentSet][i]);
		}
		BufferViewHandle cache[WorldCacheStage::CACHE_BUFFER_COUNT];
		const size_t traceIndex = m_traceNode->getSortedIndex();
		for (size_t i = 0; i < WorldCacheStage::CACHE_BUFFER_COUNT; ++i)
		{
			cache[i] = WorldCacheStage::getBufferView(gfx, (WorldCacheStage::CacheBuffer)i, getGraph()->getBufferFromNodeSlot(traceIndex, TRACE_SLOT_CACHE + i));
		}
		const size_t reprojectIndex = m_reprojectNode->getSortedIndex();
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(reprojectIndex, REPROJECT_SLOT_VISIBILITY);
		TextureViewHandle depth = getGraph()->getTextureViewFromNodeSlot(reprojectIndex, REPROJECT_SLOT_DEPTH);
		TextureViewHandle surfaces = getGraph()->getTextureViewFromNodeSlot(reprojectIndex, REPROJECT_SLOT_SURFACES);
		TextureViewHandle displacement = getGraph()->getTextureViewFromNodeSlot(reprojectIndex, REPROJECT_SLOT_DISPLACEMENT);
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
			{10, 0, 1, DescriptorPtr(&depth)},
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
			{98, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_LISTS])},
			{99, 0, 1, DescriptorPtr(&surfaces)},
			{100, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_UPDATES])},
			{101, 0, 1, DescriptorPtr(&probeBuffers[PROBE_BUFFER_ARGUMENTS])},
			{102, 0, 1, DescriptorPtr(&previousSet[PROBE_BUFFER_PROBES])},
			{103, 0, 1, DescriptorPtr(&previousSet[PROBE_BUFFER_LIGHT])},
			{104, 0, 1, DescriptorPtr(&previousSet[PROBE_BUFFER_PIXEL_LIGHT])},
			{105, 0, 1, DescriptorPtr(&displacement)}
		};
		for (PostProcessComputePassUtility* pass : { &m_reprojectPass, &m_requestPass, &m_countPass, &m_tracePass, &m_resolvePass, &m_filterPass, &m_listPass })
		{
			pass->reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		for (PostProcessComputePassUtility* pass : { &m_reprojectPass, &m_requestPass, &m_tracePass })
		{
			pass->setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
			pass->setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		}
	}

	void ScreenProbeStage::reproject(const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_runs || !m_reprojects)
		{
			return;
		}
		ProbeReprojectPushConstants constants;
		constants.startsAgain = m_clears ? 1 : 0;
		m_reprojectPass.bindForDispatch(execContext.cmdBuffer);
		m_reprojectPass.pushConstants(execContext.cmdBuffer, &constants, sizeof(constants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, divideRoundingUp(m_tilesX, GI_PROBE_BLOCK_SIZE), divideRoundingUp(m_tilesY, GI_PROBE_BLOCK_SIZE), 1);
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
			getGraph()->createEdge(connection.node, connection.slot, m_reprojectNode, REPROJECT_SLOT_VISIBILITY);
			getGraph()->createEdge(connection.node, connection.slot, m_requestNode, REQUEST_SLOT_VISIBILITY);
			break;
		case SCREENPROBE_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_reprojectNode, REPROJECT_SLOT_DEPTH);
			break;
		case SCREENPROBE_STAGE_CONNECTION_SURFACES:
			getGraph()->createEdge(connection.node, connection.slot, m_reprojectNode, REPROJECT_SLOT_SURFACES);
			getGraph()->createEdge(connection.node, connection.slot, m_requestNode, REQUEST_SLOT_SURFACES);
			break;
		case SCREENPROBE_STAGE_CONNECTION_DISPLACEMENT:
			getGraph()->createEdge(connection.node, connection.slot, m_reprojectNode, REPROJECT_SLOT_DISPLACEMENT);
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
