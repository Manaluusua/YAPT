#include <RealtimeRenderer/RealtimeMotionStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <realtime/motionTypes.h>

namespace YAPT
{
	namespace
	{
		enum MotionSlots
		{
			MOTION_SLOT_DISPLACEMENT,
			MOTION_SLOT_VISIBILITY,
			MOTION_SLOT_DEPTH
		};

		enum CopySlots
		{
			COPY_SLOT_HISTORY,
			COPY_SLOT_SOURCE
		};
	}

	RealtimeMotionStage::RealtimeMotionStage(RealtimeSceneResources* sceneResources)
		:m_sceneResources(sceneResources),
		m_motionNode(nullptr),
		m_copyNode(nullptr),
		m_renderWidth(0),
		m_renderHeight(0),
		m_keepsVisibility(false),
		m_visibilityHistoryValid(false),
		m_lastVisibilityFrame(~0ull),
		m_lastVisibilityVersions{}
	{

	}

	RealtimeMotionStage::~RealtimeMotionStage()
	{

	}

	bool RealtimeMotionStage::isReprojectionView() const
	{
		return m_debugViewVar.get() == REALTIME_DEBUG_VIEW_OPTION_REPROJECTION;
	}

	void RealtimeMotionStage::initialize(const InitializeData& data)
	{
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		m_motionPass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeMotionVectors"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_motionPass.createPipelineState();
		m_copyPass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeCopyVisibilityHistory"));
		m_copyPass.createPipelineState();
		m_debugViewVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_VIEW);
	}

	void RealtimeMotionStage::createNodes()
	{
		createMotionNode();
		createCopyNode();
	}

	void RealtimeMotionStage::createMotionNode()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
		};
		m_motionNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<RealtimeMotionStage*>(usrData)->executeMotion(execContext);
			},
			this, "motionVectors");
	}

	void RealtimeMotionStage::createCopyNode()
	{
		m_keepsVisibility = isReprojectionView();

		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA32_UINT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
		};
		m_copyNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<RealtimeMotionStage*>(usrData)->executeCopy(execContext);
			},
			this, "visibilityHistoryCopy");
	}

	bool RealtimeMotionStage::needsRecompile()
	{
		return isReprojectionView() != m_keepsVisibility;
	}

	void RealtimeMotionStage::shutdown()
	{
		m_motionPass.deinit();
		m_copyPass.deinit();
	}

	void RealtimeMotionStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		RenderGraphResourceId displacementId = m_motionNode->getRenderGraphResourceIdForSlot(MOTION_SLOT_DISPLACEMENT);
		const RenderGraphResourceDescription& displacementDesc = getGraph()->getRenderGraphResourceDescription(displacementId);
		TextureHandle displacement = data.resolutionDependantResourcesPool->requestTexture(TextureDesc(displacementDesc.resourceDimensions, displacementDesc.resourceFormat, displacementDesc.resourceUsage, m_renderWidth, m_renderHeight, 1, 1), "Realtime Displacement");
		getGraph()->setRenderGraphResourceTexture(displacementId, displacement);

		RenderGraphResourceId historyId = m_copyNode->getRenderGraphResourceIdForSlot(COPY_SLOT_HISTORY);
		const RenderGraphResourceDescription& historyDesc = getGraph()->getRenderGraphResourceDescription(historyId);
		TextureDesc textureDesc(historyDesc.resourceDimensions, historyDesc.resourceFormat, historyDesc.resourceUsage, m_keepsVisibility ? m_renderWidth : 1, m_keepsVisibility ? m_renderHeight : 1, 1, 1);
		getGraph()->setRenderGraphResourceTexture(historyId, data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Realtime Visibility History"));
	}

	JobHandle RealtimeMotionStage::prepare(const PrepareData& data)
	{
		return {};
	}

	void RealtimeMotionStage::updateVisibilityHistory()
	{
		if (!m_keepsVisibility)
		{
			m_visibilityHistoryValid = false;
			return;
		}
		const uint64_t frameIndex = getRenderer()->getFrameIndex();
		const VisibilityVersions versions = { getRenderer()->getRenderObjectManager().getLayoutVersion(), getRenderer()->getMeshManager().getVersion() };
		m_visibilityHistoryValid = m_sceneResources->getFrameHistory().isValid() && m_lastVisibilityFrame + 1 == frameIndex && m_lastVisibilityVersions == versions;
		m_lastVisibilityFrame = frameIndex;
		m_lastVisibilityVersions = versions;
	}

	JobHandle RealtimeMotionStage::update(const UpdateData& data)
	{
		updateVisibilityHistory();

		{
			const size_t nodeIndex = m_motionNode->getSortedIndex();
			TextureViewHandle displacement = getGraph()->getTextureViewFromNodeSlot(nodeIndex, MOTION_SLOT_DISPLACEMENT);
			TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(nodeIndex, MOTION_SLOT_VISIBILITY);
			TextureViewHandle depth = getGraph()->getTextureViewFromNodeSlot(nodeIndex, MOTION_SLOT_DEPTH);
			BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
			BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
			BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
			BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
			BufferViewHandle instanceWords = m_sceneResources->getInstanceMotion().getInstanceWordsView();
			BufferViewHandle objectRecords = m_sceneResources->getInstanceMotion().getObjectRecordsView();
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(&viewConstants)},
				{2, 0, 1, DescriptorPtr(&visibility)},
				{3, 0, 1, DescriptorPtr(&transforms)},
				{4, 0, 1, DescriptorPtr(&matMeshIndices)},
				{7, 0, 1, DescriptorPtr(&meshEntries)},
				{10, 0, 1, DescriptorPtr(&depth)},
				{65, 0, 1, DescriptorPtr(&instanceWords)},
				{66, 0, 1, DescriptorPtr(&objectRecords)},
				{70, 0, 1, DescriptorPtr(&displacement)}
			};
			m_motionPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
			m_motionPass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
			m_motionPass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		}

		{
			TextureViewHandle history = getGraph()->getTextureViewFromNodeSlot(m_copyNode->getSortedIndex(), COPY_SLOT_HISTORY);
			TextureViewHandle source = getGraph()->getTextureViewFromNodeSlot(m_copyNode->getSortedIndex(), COPY_SLOT_SOURCE);
			DescriptorSetUpdate updates[] = {
				{2, 0, 1, DescriptorPtr(&source)},
				{70, 0, 1, DescriptorPtr(&history)}
			};
			m_copyPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		return {};
	}

	void RealtimeMotionStage::executeMotion(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_sceneResources->getFrameHistory().haveSurfacesMoved())
		{
			dispatchForAllPixels(m_motionPass, execContext);
		}
	}

	void RealtimeMotionStage::executeCopy(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_keepsVisibility)
		{
			dispatchForAllPixels(m_copyPass, execContext);
		}
	}

	void RealtimeMotionStage::dispatchForAllPixels(PostProcessComputePassUtility& pass, const RenderGraphNodeExecutionContext& execContext)
	{
		pass.dispatch(execContext.cmdBuffer, (m_renderWidth + MOTION_GROUP_SIZE - 1) / MOTION_GROUP_SIZE, (m_renderHeight + MOTION_GROUP_SIZE - 1) / MOTION_GROUP_SIZE, 1);
	}

	RenderStageConnection RealtimeMotionStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case REALTIMEMOTION_STAGE_CONNECTION_DISPLACEMENT:
			conn = { m_motionNode, MOTION_SLOT_DISPLACEMENT };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void RealtimeMotionStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case REALTIMEMOTION_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_motionNode, MOTION_SLOT_DEPTH);
			break;
		case REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_motionNode, MOTION_SLOT_VISIBILITY);
			getGraph()->createEdge(connection.node, connection.slot, m_copyNode, COPY_SLOT_SOURCE);
			break;
		case REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY_HISTORY:
			getGraph()->createEdge(connection.node, connection.slot, m_copyNode, COPY_SLOT_HISTORY);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
