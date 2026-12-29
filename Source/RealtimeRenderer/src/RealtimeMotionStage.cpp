#include <RealtimeRenderer/RealtimeMotionStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <realtime/motionTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_HISTORY,
			SLOT_SOURCE
		};

		enum Copies
		{
			COPY_DEPTH,
			COPY_VISIBILITY
		};
	}

	RealtimeMotionStage::RealtimeMotionStage(RealtimeSceneResources* sceneResources)
		:m_sceneResources(sceneResources),
		m_nodes{},
		m_histories{},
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
		const char* const pipelineNames[CopyCount] = { "realtimeCopyDepthHistory", "realtimeCopyVisibilityHistory" };
		for (uint32_t i = 0; i < CopyCount; ++i)
		{
			m_passes[i].init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline(pipelineNames[i]));
			m_passes[i].createPipelineState();
		}
		m_debugViewVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_VIEW);
	}

	void RealtimeMotionStage::createNodes()
	{
		m_keepsVisibility = isReprojectionView();

		const ResourceFormat formats[CopyCount] = { ResourceFormat::R32_SFLOAT, ResourceFormat::RGBA32_UINT };
		const char* const names[CopyCount] = { "depthHistoryCopy", "visibilityHistoryCopy" };
		const RenderGraphNodeExecutionCallback callbacks[CopyCount] =
		{
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<RealtimeMotionStage*>(usrData)->execute(COPY_DEPTH, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<RealtimeMotionStage*>(usrData)->execute(COPY_VISIBILITY, execContext); }
		};
		for (uint32_t i = 0; i < CopyCount; ++i)
		{
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, formats[i], RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
			};
			m_nodes[i] = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, callbacks[i], this, names[i]);
		}
	}

	bool RealtimeMotionStage::needsRecompile()
	{
		return isReprojectionView() != m_keepsVisibility;
	}

	void RealtimeMotionStage::shutdown()
	{
		for (PostProcessComputePassUtility& pass : m_passes)
		{
			pass.deinit();
		}
	}

	void RealtimeMotionStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		const char* const names[CopyCount] = { "Realtime Depth History", "Realtime Visibility History" };
		for (uint32_t i = 0; i < CopyCount; ++i)
		{
			const bool isUsed = i != COPY_VISIBILITY || m_keepsVisibility;
			RenderGraphResourceId resId = m_nodes[i]->getRenderGraphResourceIdForSlot(SLOT_HISTORY);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, isUsed ? m_renderWidth : 1, isUsed ? m_renderHeight : 1, 1, 1);
			m_histories[i] = data.resolutionDependantResourcesPool->requestTexture(textureDesc, names[i]);
			getGraph()->setRenderGraphResourceTexture(resId, m_histories[i]);
		}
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

		const uint32_t sourceRegisters[CopyCount] = { 10, 2 };
		for (uint32_t i = 0; i < CopyCount; ++i)
		{
			TextureViewHandle history = getGraph()->getTextureViewFromNodeSlot(m_nodes[i]->getSortedIndex(), SLOT_HISTORY);
			TextureViewHandle source = getGraph()->getTextureViewFromNodeSlot(m_nodes[i]->getSortedIndex(), SLOT_SOURCE);
			DescriptorSetUpdate updates[] = {
				{sourceRegisters[i], 0, 1, DescriptorPtr(&source)},
				{70, 0, 1, DescriptorPtr(&history)}
			};
			m_passes[i].reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		return {};
	}

	void RealtimeMotionStage::execute(uint32_t copyIndex, const RenderGraphNodeExecutionContext& execContext)
	{
		if (copyIndex == COPY_VISIBILITY && !m_keepsVisibility)
		{
			return;
		}
		uint32_t groupsX = (m_renderWidth + REALTIME_HISTORY_COPY_GROUP_SIZE - 1) / REALTIME_HISTORY_COPY_GROUP_SIZE;
		uint32_t groupsY = (m_renderHeight + REALTIME_HISTORY_COPY_GROUP_SIZE - 1) / REALTIME_HISTORY_COPY_GROUP_SIZE;
		m_passes[copyIndex].dispatch(execContext.cmdBuffer, groupsX, groupsY, 1);
	}

	RenderStageConnection RealtimeMotionStage::getOutputConnection(size_t id)
	{
		assert(false && "Stage connection id not recognized");
		return {};
	}

	void RealtimeMotionStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case REALTIMEMOTION_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[COPY_DEPTH], SLOT_SOURCE);
			break;
		case REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[COPY_VISIBILITY], SLOT_SOURCE);
			break;
		case REALTIMEMOTION_STAGE_CONNECTION_DEPTH_HISTORY:
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[COPY_DEPTH], SLOT_HISTORY);
			break;
		case REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY_HISTORY:
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[COPY_VISIBILITY], SLOT_HISTORY);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
