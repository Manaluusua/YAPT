#include <RealtimeRenderer/VisibilityDebugResolveStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeMotionStage.h>
#include <Renderer/Shared/RenderPipeline/CullingStage.h>

namespace YAPT
{
	VisibilityDebugResolveStage::VisibilityDebugResolveStage(RealtimeSceneResources* sceneResources, CullingStage* depthPyramidSource, const RealtimeMotionStage* motionStage)
		:m_sceneResources(sceneResources),
		m_depthPyramidSource(depthPyramidSource),
		m_motionStage(motionStage),
		m_resolveNode(nullptr),
		m_colorTarget(YAPT_NULL_HANDLE)
	{

	}

	VisibilityDebugResolveStage::~VisibilityDebugResolveStage()
	{

	}

	void VisibilityDebugResolveStage::initialize(const InitializeData& data)
	{
		const ShaderLibrary::ShaderPipelineInfo* resolve = getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeVisibilityDebugResolve");
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		m_resolvePass.init(getRenderer(), resolve, nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_resolvePass.getPipelineStateHelper().setDefaults();
	}

	void VisibilityDebugResolveStage::createNodes()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::RGBA8_SRGB,
				RESOURCE_USAGE_RENDER_TARGET_TEXTURE,
				ACCESS_FLAGS_READ_WRITE,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				m_depthPyramidSource->getDepthPyramidMipCount(),
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)}
		};

		m_resolveNode = getGraph()->createRenderNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<VisibilityDebugResolveStage*>(usrData)->execute(execContext);
			},
			this, "visibilityDebugResolve");
	}

	void VisibilityDebugResolveStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_resolvePass.setRenderPass(m_resolveNode);
	}

	void VisibilityDebugResolveStage::shutdown()
	{
		m_resolvePass.deinit();
	}

	void VisibilityDebugResolveStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		RenderGraphResourceId renderTargetResId = m_resolveNode->getRenderGraphResourceIdForSlot(0);
		const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(renderTargetResId);

		TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1);
		m_colorTarget = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Visibility Debug Resolve Target");
		getGraph()->setRenderGraphResourceTexture(renderTargetResId, m_colorTarget);

		m_resolvePass.setViewportSize(data.newRenderResolutionWidth, data.newRenderResolutionHeight);
		m_resolvePass.createPsoIfRenderPassChanged();
	}

	JobHandle VisibilityDebugResolveStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle VisibilityDebugResolveStage::update(const UpdateData& data)
	{
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 1);
		TextureViewHandle depth = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 2);
		TextureViewHandle depthPyramid = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 3);
		TextureViewHandle litColor = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 4);
		TextureViewHandle litColorHdr = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 5);
		TextureViewHandle previousSurfaces = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 6);
		TextureViewHandle previousVisibility = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 7);
		TextureViewHandle displacement = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 8);
		TextureViewHandle giDebugColor = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 9);
		TextureViewHandle reflection = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 10);
		TextureViewHandle reflectionRayLight = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 11);
		TextureViewHandle reflectionHistoryView = getGraph()->getTextureViewFromNodeSlot(m_resolveNode->getSortedIndex(), 12);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewHandle meshlets = m_sceneResources->getMeshManager()->getMeshletBufferViewHandle();

		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{1, 0, 1, DescriptorPtr(&litColor)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{6, 0, 1, DescriptorPtr(&materialEntries)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{8, 0, 1, DescriptorPtr(&meshlets)},
			{10, 0, 1, DescriptorPtr(&depth)},
			{11, 0, 1, DescriptorPtr(&depthPyramid)},
			{26, 0, 1, DescriptorPtr(&litColorHdr)},
			{67, 0, 1, DescriptorPtr(&displacement)},
			{68, 0, 1, DescriptorPtr(&previousSurfaces)},
			{69, 0, 1, DescriptorPtr(&previousVisibility)},
			{80, 0, 1, DescriptorPtr(&giDebugColor)},
			{112, 0, 1, DescriptorPtr(&reflection)},
			{116, 0, 1, DescriptorPtr(&reflectionRayLight)},
			{128, 0, 1, DescriptorPtr(&reflectionHistoryView)}
		};
		m_resolvePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_resolvePass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_resolvePass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		return {};
	}

	void VisibilityDebugResolveStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		PushConstants pushConstants;
		pushConstants.debugView = (uint32_t)m_sceneResources->getDebugView();
		pushConstants.pyramidMip = (uint32_t)m_sceneResources->getDebugPyramidMip();
		pushConstants.visibilityHistoryIsValid = m_motionStage->isVisibilityHistoryValid() ? 1u : 0u;
		m_resolvePass.drawFullscreenPass(execContext.cmdBuffer, &pushConstants, sizeof(pushConstants));
	}

	RenderStageConnection VisibilityDebugResolveStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn;
		switch (id)
		{
		case VISIBILITYRESOLVE_STAGE_CONNECTION_COLOR:
			conn.node = m_resolveNode;
			conn.slot = 0;
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY_HISTORY:
			conn.node = m_resolveNode;
			conn.slot = 7;
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void VisibilityDebugResolveStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 1);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 2);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_DEPTH_PYRAMID:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 3);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_LIT_COLOR:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 4);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_LIT_COLOR_HDR:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 5);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_PREVIOUS_SURFACES:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 6);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_DISPLACEMENT:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 8);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_GI_DEBUG_COLOR:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 9);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 10);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION_RAY_LIGHT:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 11);
			break;
		case VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION_HISTORY_VIEW:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, 12);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
