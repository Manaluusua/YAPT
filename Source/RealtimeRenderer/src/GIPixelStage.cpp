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
			SLOT_VISIBILITY
		};
	}

	GIPixelStage::GIPixelStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_giData(giData),
		m_node(nullptr),
		m_hasFullTextures(false),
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
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeGIPixels"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_pass.createPipelineState();
	}

	void GIPixelStage::createNodes()
	{
		m_hasFullTextures = m_giData->usesWorldCache();

		const RenderGraphNodeSlotDefinition cache = { WorldCacheStage::getBufferSlotDefinition() };
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			cache, cache, cache, cache, cache,
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_UINT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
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
		return m_giData->usesWorldCache() != m_hasFullTextures;
	}

	void GIPixelStage::shutdown()
	{
		if (m_giData->isSupported())
		{
			m_pass.deinit();
		}
	}

	void GIPixelStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		const char* const names[] = { "GI Pixel Light", "GI Pixel Direction" };
		for (size_t i = 0; i < (size_t)countOf(names); ++i)
		{
			RenderGraphResourceId resId = m_node->getRenderGraphResourceIdForSlot(SLOT_LIGHT + i);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, m_hasFullTextures ? m_renderWidth : 1, m_hasFullTextures ? m_renderHeight : 1, 1, 1);
			getGraph()->setRenderGraphResourceTexture(resId, data.resolutionDependantResourcesPool->requestTexture(textureDesc, names[i]));
		}
	}

	JobHandle GIPixelStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle GIPixelStage::update(const UpdateData& data)
	{
		return {};
	}

	void GIPixelStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		//without a scene the cache doesn't run either
		if (!m_hasFullTextures || !m_giData->isRunning() || getRenderer()->getSceneGpuData()->getTopLevelAccelerationStructure() == YAPT_NULL_HANDLE)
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
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{74, 0, 1, DescriptorPtr(&light)},
			{75, 0, 1, DescriptorPtr(&direction)},
			{86, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_KEYS])},
			{87, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUEST_FRAMES])},
			{88, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_CELLS])},
			{89, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_STATE])},
			{90, 0, 1, DescriptorPtr(&cache[WorldCacheStage::CACHE_BUFFER_REQUESTS])}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_pass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_pass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		m_pass.dispatch(execContext.cmdBuffer, (m_renderWidth + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, (m_renderHeight + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, 1);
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
		if (id == GIPIXEL_STAGE_CONNECTION_VISIBILITY)
		{
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBILITY);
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
