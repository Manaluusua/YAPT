#include <RealtimeRenderer/LightingCompositeStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_COLOR,
			SLOT_DIFFUSE,
			SLOT_SPECULAR,
			SLOT_SHADING_INFO,
			SLOT_SCATTERED_DIFFUSE
		};
	}

	LightingCompositeStage::LightingCompositeStage(RealtimeSceneResources* sceneResources)
		:m_sceneResources(sceneResources),
		m_node(nullptr),
		m_colorTarget(YAPT_NULL_HANDLE),
		m_pushConstants{}
	{

	}

	LightingCompositeStage::~LightingCompositeStage()
	{

	}

	void LightingCompositeStage::setSubsurfaceEnabled(bool enabled)
	{
		m_pushConstants.subsurfaceEnabled = enabled ? 1 : 0;
	}

	void LightingCompositeStage::initialize(const InitializeData& data)
	{
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeLightingComposite"), nullptr, 0);
		m_pass.getPipelineStateHelper().setDefaults();
	}

	void LightingCompositeStage::createNodes()
	{
		const RenderGraphTextureSlotDefinition input(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT, 1, 1);
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_RENDER_TARGET_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_FRAGMENT, 1, 1)},
			{input},
			{input},
			{input},
			{input}
		};

		m_node = getGraph()->createRenderNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<LightingCompositeStage*>(usrData)->execute(execContext);
			},
			this, "realtimeLightingComposite");
	}

	void LightingCompositeStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_pass.setRenderPass(m_node);
	}

	void LightingCompositeStage::shutdown()
	{
		m_pass.deinit();
	}

	void LightingCompositeStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		RenderGraphResourceId resId = m_node->getRenderGraphResourceIdForSlot(SLOT_COLOR);
		const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);

		TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1);
		m_colorTarget = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Realtime Lit Color Target");
		getGraph()->setRenderGraphResourceTexture(resId, m_colorTarget);

		m_pass.setViewportSize(data.newRenderResolutionWidth, data.newRenderResolutionHeight);
		m_pass.createPsoIfRenderPassChanged();
	}

	JobHandle LightingCompositeStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle LightingCompositeStage::update(const UpdateData& data)
	{
		TextureViewHandle diffuse = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_DIFFUSE);
		TextureViewHandle specular = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_SPECULAR);
		TextureViewHandle shadingInfo = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADING_INFO);
		TextureViewHandle scatteredDiffuse = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_SCATTERED_DIFFUSE);

		DescriptorSetUpdate updates[] = {
			{1, 0, 1, DescriptorPtr(&diffuse)},
			{2, 0, 1, DescriptorPtr(&specular)},
			{5, 0, 1, DescriptorPtr(&shadingInfo)},
			{10, 0, 1, DescriptorPtr(&scatteredDiffuse)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));

		m_pushConstants.debugView = (uint32_t)m_sceneResources->getDebugView();
		return {};
	}

	void LightingCompositeStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		m_pass.drawFullscreenPass(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
	}

	RenderStageConnection LightingCompositeStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn;
		switch (id)
		{
		case LIGHTINGCOMPOSITE_STAGE_CONNECTION_COLOR:
			conn.node = m_node;
			conn.slot = SLOT_COLOR;
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void LightingCompositeStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case LIGHTINGCOMPOSITE_STAGE_CONNECTION_DIFFUSE:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_DIFFUSE);
			break;
		case LIGHTINGCOMPOSITE_STAGE_CONNECTION_SPECULAR:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SPECULAR);
			break;
		case LIGHTINGCOMPOSITE_STAGE_CONNECTION_SHADING_INFO:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADING_INFO);
			break;
		case LIGHTINGCOMPOSITE_STAGE_CONNECTION_SCATTERED_DIFFUSE:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SCATTERED_DIFFUSE);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
