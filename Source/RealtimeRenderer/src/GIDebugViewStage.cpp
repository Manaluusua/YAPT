#include <RealtimeRenderer/GIDebugViewStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <RealtimeRenderer/ScreenProbeStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_COLOR,
			SLOT_LIGHT,
			SLOT_VISIBILITY,
			SLOT_CACHE_KEYS,
			SLOT_PROBES,
			SLOT_PROBE_REQUESTS
		};
	}

	GIDebugViewStage::GIDebugViewStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_giData(giData),
		m_node(nullptr),
		m_hasFullTexture(false),
		m_renderWidth(0),
		m_renderHeight(0)
	{

	}

	GIDebugViewStage::~GIDebugViewStage()
	{

	}

	PostProcessComputePassUtility* GIDebugViewStage::getSelectedPass()
	{
		switch (m_debugViewVar.get())
		{
		case REALTIME_DEBUG_VIEW_OPTION_GI_INDIRECT:
			return &m_lightPass;
		case REALTIME_DEBUG_VIEW_OPTION_GI_CELLS:
			return &m_cellsPass;
		case REALTIME_DEBUG_VIEW_OPTION_GI_PROBES:
			return &m_probesPass;
		case REALTIME_DEBUG_VIEW_OPTION_GI_UPDATES:
			return &m_updatesPass;
		default:
			return nullptr;
		}
	}

	void GIDebugViewStage::initialize(const InitializeData& data)
	{
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		m_lightPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIDebugView"));
		m_lightPass.createPipelineState();
		m_probesPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIDebugProbes"));
		m_probesPass.createPipelineState();
		m_updatesPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIDebugUpdates"));
		m_updatesPass.createPipelineState();
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		m_cellsPass.init(getRenderer(), shaders->getShaderPipeline("realtimeGIDebugCells"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_cellsPass.createPipelineState();
		m_debugViewVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_VIEW);
	}

	void GIDebugViewStage::createNodes()
	{
		m_hasFullTexture = getSelectedPass() != nullptr;

		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)}
		};
		m_node = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<GIDebugViewStage*>(usrData)->execute(execContext);
			},
			this, "giDebugView");
	}

	bool GIDebugViewStage::needsRecompile()
	{
		return (getSelectedPass() != nullptr) != m_hasFullTexture;
	}

	void GIDebugViewStage::shutdown()
	{
		m_lightPass.deinit();
		m_cellsPass.deinit();
		m_probesPass.deinit();
		m_updatesPass.deinit();
	}

	void GIDebugViewStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		RenderGraphResourceId resId = m_node->getRenderGraphResourceIdForSlot(SLOT_COLOR);
		const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
		TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, m_hasFullTexture ? m_renderWidth : 1, m_hasFullTexture ? m_renderHeight : 1, 1, 1);
		getGraph()->setRenderGraphResourceTexture(resId, data.resolutionDependantResourcesPool->requestTexture(textureDesc, "GI Debug View"));
	}

	JobHandle GIDebugViewStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle GIDebugViewStage::update(const UpdateData& data)
	{
		const size_t nodeIndex = m_node->getSortedIndex();
		TextureViewHandle color = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_COLOR);
		TextureViewHandle light = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_LIGHT);
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_VISIBILITY);
		BufferViewHandle cacheKeys = WorldCacheStage::getBufferView(getRenderer()->getGfxHandle(), WorldCacheStage::CACHE_BUFFER_KEYS, getGraph()->getBufferFromNodeSlot(nodeIndex, SLOT_CACHE_KEYS));
		BufferViewHandle probes = ScreenProbeStage::getBufferView(getRenderer()->getGfxHandle(), ScreenProbeStage::PROBE_BUFFER_PROBES, getGraph()->getBufferFromNodeSlot(nodeIndex, SLOT_PROBES));
		BufferViewHandle probeRequests = ScreenProbeStage::getBufferView(getRenderer()->getGfxHandle(), ScreenProbeStage::PROBE_BUFFER_REQUESTS, getGraph()->getBufferFromNodeSlot(nodeIndex, SLOT_PROBE_REQUESTS));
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
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{72, 0, 1, DescriptorPtr(&light)},
			{79, 0, 1, DescriptorPtr(&color)},
			{86, 0, 1, DescriptorPtr(&cacheKeys)},
			{94, 0, 1, DescriptorPtr(&probes)},
			{108, 0, 1, DescriptorPtr(&probeRequests)}
		};
		m_lightPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_cellsPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_probesPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_updatesPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_cellsPass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_cellsPass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		return {};
	}

	void GIDebugViewStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_hasFullTexture)
		{
			getSelectedPass()->dispatch(execContext.cmdBuffer, (m_renderWidth + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, (m_renderHeight + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, 1);
		}
	}

	RenderStageConnection GIDebugViewStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case GIDEBUGVIEW_STAGE_CONNECTION_COLOR:
			conn = { m_node, SLOT_COLOR };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void GIDebugViewStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case GIDEBUGVIEW_STAGE_CONNECTION_LIGHT:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_LIGHT);
			break;
		case GIDEBUGVIEW_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBILITY);
			break;
		case GIDEBUGVIEW_STAGE_CONNECTION_CACHE_KEYS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_CACHE_KEYS);
			break;
		case GIDEBUGVIEW_STAGE_CONNECTION_PROBES:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_PROBES);
			break;
		case GIDEBUGVIEW_STAGE_CONNECTION_PROBE_REQUESTS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_PROBE_REQUESTS);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
