#include <RealtimeRenderer/GIDebugViewStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_COLOR,
			SLOT_LIGHT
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

	bool GIDebugViewStage::isSelected() const
	{
		return m_debugViewVar.get() == REALTIME_DEBUG_VIEW_OPTION_GI_INDIRECT;
	}

	void GIDebugViewStage::initialize(const InitializeData& data)
	{
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeGIDebugView"));
		m_pass.createPipelineState();
		m_debugViewVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_VIEW);
	}

	void GIDebugViewStage::createNodes()
	{
		m_hasFullTexture = isSelected();

		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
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
		return isSelected() != m_hasFullTexture;
	}

	void GIDebugViewStage::shutdown()
	{
		m_pass.deinit();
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
		TextureViewHandle color = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_COLOR);
		TextureViewHandle light = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_LIGHT);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{72, 0, 1, DescriptorPtr(&light)},
			{79, 0, 1, DescriptorPtr(&color)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		return {};
	}

	void GIDebugViewStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_hasFullTexture)
		{
			m_pass.dispatch(execContext.cmdBuffer, (m_renderWidth + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, (m_renderHeight + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, 1);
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
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
