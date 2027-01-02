#include <RealtimeRenderer/GIPixelStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_CACHE,
			SLOT_LIGHT = SLOT_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT,
			SLOT_DIRECTION,
			SLOT_VISIBILITY,
			SLOT_SURFACES,
			SLOT_PROBES,
			SLOT_PROBE_LIGHT,
			SLOT_PROBE_LISTS,
			SLOT_DEPTH,
			SLOT_PREVIOUS_SURFACES,
			SLOT_DISPLACEMENT,
			SLOT_PREVIOUS_LIGHT
		};

		//keep in sync with realtime/gi/giPixels.comp
		struct GIPixelPushConstants
		{
			uint32_t hasHistory;
		};
	}

	GIPixelStage::GIPixelStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_giData(giData),
		m_node(nullptr),
		m_lightTextures{},
		m_currentLight(0),
		m_hasFullTextures(false),
		m_isLightValid(false),
		m_runs(false),
		m_hasHistory(false),
		m_lastMode(GI_MODE_OFF),
		m_renderWidth(0),
		m_renderHeight(0)
	{

	}

	GIPixelStage::~GIPixelStage()
	{

	}

	void GIPixelStage::initialize(const InitializeData& data)
	{
		if (!m_giData->isSupported())
		{
			return;
		}
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		m_cellsPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIPixels"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_cellsPass.createPipelineState();
		m_probesPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIPixelsFromProbes"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_probesPass.createPipelineState();
	}

	void GIPixelStage::createNodes()
	{
		m_hasFullTextures = m_giData->usesPixelStage();

		const RenderGraphNodeSlotDefinition cache = { WorldCacheStage::getBufferSlotDefinition() };
		const RenderGraphNodeSlotDefinition sampledTexture = { RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1) };
		const RenderGraphNodeSlotDefinition readBuffer = { RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE) };
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			cache, cache, cache, cache, cache,
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_UINT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			sampledTexture, sampledTexture,
			readBuffer, readBuffer, readBuffer,
			sampledTexture, sampledTexture, sampledTexture,
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
		};
		m_node = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<GIPixelStage*>(usrData)->execute(execContext);
			},
			this, "giPixels");
	}

	bool GIPixelStage::needsRecompile()
	{
		return m_giData->usesPixelStage() != m_hasFullTextures;
	}

	void GIPixelStage::shutdown()
	{
		if (m_giData->isSupported())
		{
			m_cellsPass.deinit();
			m_probesPass.deinit();
		}
	}

	void GIPixelStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		const uint32_t width = m_hasFullTextures ? m_renderWidth : 1;
		const uint32_t height = m_hasFullTextures ? m_renderHeight : 1;
		//written and sampled in turns
		const ResourceUsage usage = RESOURCE_USAGE_STORAGE_TEXTURE | RESOURCE_USAGE_SAMPLED_TEXTURE;
		const char* const names[] = { "GI Pixel Light 0", "GI Pixel Light 1" };
		for (size_t i = 0; i < (size_t)countOf(m_lightTextures); ++i)
		{
			const TextureHandle previous = m_lightTextures[i];
			m_lightTextures[i] = data.resolutionDependantResourcesPool->requestTexture(TextureDesc(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, usage, width, height, 1, 1), names[i]);
			m_isLightValid = m_isLightValid && m_lightTextures[i] == previous;
		}
		bindTextures();
		getGraph()->setRenderGraphResourceTexture(m_node->getRenderGraphResourceIdForSlot(SLOT_DIRECTION),
			data.resolutionDependantResourcesPool->requestTexture(TextureDesc(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_UINT, usage, width, height, 1, 1), "GI Pixel Direction"));
	}

	void GIPixelStage::bindTextures()
	{
		getGraph()->setRenderGraphResourceTexture(m_node->getRenderGraphResourceIdForSlot(SLOT_LIGHT), m_lightTextures[m_currentLight]);
		getGraph()->setRenderGraphResourceTexture(m_node->getRenderGraphResourceIdForSlot(SLOT_PREVIOUS_LIGHT), m_lightTextures[1 - m_currentLight]);
	}

	JobHandle GIPixelStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle GIPixelStage::update(const UpdateData& data)
	{
		if (m_hasFullTextures && m_giData->isRunning())
		{
			m_currentLight = 1 - m_currentLight;
			bindTextures();
		}
		return {};
	}

	void GIPixelStage::beforeExecute(const ExecuteData& data)
	{
		//without a scene the cache doesn't run either
		m_runs = m_hasFullTextures && m_giData->isRunning() && getRenderer()->getSceneGpuData()->getTopLevelAccelerationStructure() != YAPT_NULL_HANDLE;
		m_hasHistory = m_isLightValid && m_giData->hasHistory() && m_giData->getMode() == m_lastMode;
		m_lastMode = m_giData->getMode();
		//when nothing changed, the last light is still right
		m_isLightValid = m_runs || (m_isLightValid && !m_giData->hasChanged());
	}

	void GIPixelStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_runs)
		{
			return;
		}

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		const size_t nodeIndex = m_node->getSortedIndex();
		BufferViewHandle cache[WorldCacheStage::CACHE_BUFFER_COUNT];
		for (size_t i = 0; i < WorldCacheStage::CACHE_BUFFER_COUNT; ++i)
		{
			cache[i] = WorldCacheStage::getBufferView(gfx, (WorldCacheStage::CacheBuffer)i, getGraph()->getBufferFromNodeSlot(nodeIndex, SLOT_CACHE + i));
		}
		TextureViewHandle light = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_LIGHT);
		TextureViewHandle direction = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_DIRECTION);
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_VISIBILITY);
		TextureViewHandle surfaces = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_SURFACES);
		TextureViewHandle depth = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_DEPTH);
		TextureViewHandle previousSurfaces = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_PREVIOUS_SURFACES);
		TextureViewHandle displacement = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_DISPLACEMENT);
		TextureViewHandle previousLight = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_PREVIOUS_LIGHT);
		BufferViewHandle probes = ScreenProbeStage::getBufferView(gfx, ScreenProbeStage::PROBE_BUFFER_PROBES, getGraph()->getBufferFromNodeSlot(nodeIndex, SLOT_PROBES));
		BufferViewHandle probeLight = ScreenProbeStage::getBufferView(gfx, ScreenProbeStage::PROBE_BUFFER_PIXEL_LIGHT, getGraph()->getBufferFromNodeSlot(nodeIndex, SLOT_PROBE_LIGHT));
		BufferViewHandle probeLists = ScreenProbeStage::getBufferView(gfx, ScreenProbeStage::PROBE_BUFFER_LISTS, getGraph()->getBufferFromNodeSlot(nodeIndex, SLOT_PROBE_LISTS));
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		//a pass ignores what its shader doesn't use
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{10, 0, 1, DescriptorPtr(&depth)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{74, 0, 1, DescriptorPtr(&light)},
			{75, 0, 1, DescriptorPtr(&direction)},
			{86, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_KEYS])},
			{87, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUEST_FRAMES])},
			{88, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_CELLS])},
			{89, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_STATE])},
			{90, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUESTS])},
			{94, 0, 1, DescriptorPtr(&probes)},
			{97, 0, 1, DescriptorPtr(&probeLight)},
			{98, 0, 1, DescriptorPtr(&probeLists)},
			{99, 0, 1, DescriptorPtr(&surfaces)},
			{105, 0, 1, DescriptorPtr(&displacement)},
			{106, 0, 1, DescriptorPtr(&previousLight)},
			{107, 0, 1, DescriptorPtr(&previousSurfaces)}
		};
		const bool fromProbes = m_giData->usesProbes();
		PostProcessComputePassUtility& pass = fromProbes ? m_probesPass : m_cellsPass;
		pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		pass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		pass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		pass.bindForDispatch(execContext.cmdBuffer);
		if (fromProbes)
		{
			GIPixelPushConstants constants;
			constants.hasHistory = m_hasHistory ? 1 : 0;
			pass.pushConstants(execContext.cmdBuffer, &constants, sizeof(constants));
		}
		Gfx::dispatch(gfx, execContext.cmdBuffer, (m_renderWidth + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, (m_renderHeight + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, 1);
	}

	RenderStageConnection GIPixelStage::getOutputConnection(size_t id)
	{
		if (id >= GIPIXEL_STAGE_CONNECTION_REQUESTED_CACHE && id < GIPIXEL_STAGE_CONNECTION_REQUESTED_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT)
		{
			return { m_node, SLOT_CACHE + id - GIPIXEL_STAGE_CONNECTION_REQUESTED_CACHE };
		}
		assert((id == GIPIXEL_STAGE_CONNECTION_LIGHT || id == GIPIXEL_STAGE_CONNECTION_DIRECTION) && "Stage connection id not recognized");
		return { m_node, id == GIPIXEL_STAGE_CONNECTION_LIGHT ? size_t(SLOT_LIGHT) : size_t(SLOT_DIRECTION) };
	}

	void GIPixelStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		if (id >= GIPIXEL_STAGE_CONNECTION_VISIBILITY && id <= GIPIXEL_STAGE_CONNECTION_DISPLACEMENT)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBILITY + id - GIPIXEL_STAGE_CONNECTION_VISIBILITY);
		}
		else if (id >= GIPIXEL_STAGE_CONNECTION_CACHE && id < GIPIXEL_STAGE_CONNECTION_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_CACHE + id - GIPIXEL_STAGE_CONNECTION_CACHE);
		}
		else
		{
			assert(false && "Stage connection id not recognized");
		}
	}
}
