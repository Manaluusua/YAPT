#include <RealtimeRenderer/ShadowPoseStage.h>
#include <RealtimeRenderer/ShadowViewManager.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>

namespace YAPT
{
	namespace
	{
		enum ResolveSlots { RESOLVE_SLOT_HEADERS, RESOLVE_SLOT_POSES, RESOLVE_SLOT_POSE_STATES, RESOLVE_SLOT_VIEWS, RESOLVE_SLOT_FRAME_STATES, RESOLVE_SLOT_COUNT };
		enum CommitSlots { COMMIT_SLOT_HEADERS, COMMIT_SLOT_SCRATCH, COMMIT_SLOT_VIEWS, COMMIT_SLOT_FRAME_STATES, COMMIT_SLOT_POSES, COMMIT_SLOT_POSE_STATES, COMMIT_SLOT_ALLOC_STATE, COMMIT_SLOT_COUNT };

		const size_t VIEWS_SIZE = size_t(SHADOW_MAX_VIEWS) * sizeof(ShadowViewGPU);
		const size_t STATES_SIZE = size_t(SHADOW_MAX_VIEWS) * SHADOW_POSE_STATE_SIZE_IN_BYTES;

		RenderGraphBufferSlotDefinition storage(AccessFlags access)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, access, SHADERSTAGE_COMPUTE);
		}

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}
	}

	ShadowPoseStage::ShadowPoseStage(ShadowViewManager* shadowViews)
		:m_shadowViews(shadowViews),
		m_resolveNode(nullptr),
		m_commitNode(nullptr),
		m_poses(YAPT_NULL_HANDLE),
		m_poseStates(YAPT_NULL_HANDLE),
		m_views(YAPT_NULL_HANDLE),
		m_frameStates(YAPT_NULL_HANDLE),
		m_pushConstants{},
		m_cameraPosition(0.f),
		m_needsReset(true)
	{

	}

	ShadowPoseStage::~ShadowPoseStage()
	{

	}

	BufferViewHandle ShadowPoseStage::getViewsView(GfxApiHandle gfx, BufferHandle views)
	{
		BufferViewDesc desc;
		desc.offsetInBytes = 0;
		desc.sizeInBytes = YAPT_BUFFER_WHOLE_RESOURCE;
		desc.structureStrideInBytes = sizeof(ShadowViewGPU);
		desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_NONE;
		return Gfx::getBufferView(gfx, views, desc);
	}

	void ShadowPoseStage::setCameraPosition(const vec3& positionWS)
	{
		m_cameraPosition = positionWS;
	}

	void ShadowPoseStage::initialize(const InitializeData& data)
	{
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		m_resolvePass.init(getRenderer(), shaders->getShaderPipeline("realtimeShadowResolvePoses"));
		m_resolvePass.createPipelineState();
		m_commitPass.init(getRenderer(), shaders->getShaderPipeline("realtimeShadowCommitPoses"));
		m_commitPass.createPipelineState();
		m_needsReset = true;
	}

	void ShadowPoseStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		{
			RenderGraphNodeSlotDefinition slotdefs[RESOLVE_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE),
				storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE) };
			m_resolveNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ShadowPoseStage* stage = static_cast<ShadowPoseStage*>(usrData);
					stage->execute(stage->m_resolvePass, (stage->m_pushConstants.viewCount + SHADOW_TILE_GROUP_SIZE - 1) / SHADOW_TILE_GROUP_SIZE, execContext);
				}, this, "shadowResolvePosesNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[COMMIT_SLOT_COUNT] = { storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ), storage(ACCESS_FLAGS_READ),
				storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ) };
			m_commitNode = graph->createComputeNode(countOf(slotdefs), slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					ShadowPoseStage* stage = static_cast<ShadowPoseStage*>(usrData);
					stage->execute(stage->m_commitPass, stage->m_pushConstants.viewCount, execContext);
				}, this, "shadowCommitPosesNode");
		}
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_VIEWS, m_commitNode, COMMIT_SLOT_VIEWS);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_FRAME_STATES, m_commitNode, COMMIT_SLOT_FRAME_STATES);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_POSES, m_commitNode, COMMIT_SLOT_POSES);
		graph->createEdge(m_resolveNode, RESOLVE_SLOT_POSE_STATES, m_commitNode, COMMIT_SLOT_POSE_STATES);

		//carry over to the next frame
		graph->markSlotUsedAfterGraph(m_commitNode, COMMIT_SLOT_HEADERS);
		graph->markSlotUsedAfterGraph(m_commitNode, COMMIT_SLOT_POSES);
		graph->markSlotUsedAfterGraph(m_commitNode, COMMIT_SLOT_POSE_STATES);
	}

	void ShadowPoseStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraph* graph = getGraph();
		GfxApiHandle gfx = getRenderer()->getGfxHandle();

		RenderGraphResourceId posesId = m_resolveNode->getRenderGraphResourceIdForSlot(RESOLVE_SLOT_POSES);
		RenderGraphResourceId poseStatesId = m_resolveNode->getRenderGraphResourceIdForSlot(RESOLVE_SLOT_POSE_STATES);
		if (m_poses == YAPT_NULL_HANDLE)
		{
			m_poses = Gfx::createBuffer(gfx, BufferDesc(graph->getRenderGraphResourceDescription(posesId).resourceUsage, VIEWS_SIZE), ResourceStateDescription::defaultInitialResourceState(), "Realtime Shadow Poses");
			m_poseStates = Gfx::createBuffer(gfx, BufferDesc(graph->getRenderGraphResourceDescription(poseStatesId).resourceUsage, STATES_SIZE), ResourceStateDescription::defaultInitialResourceState(), "Realtime Shadow Pose States");
		}
		graph->setRenderGraphResourceBuffer(posesId, m_poses);
		graph->setRenderGraphResourceBuffer(poseStatesId, m_poseStates);

		RenderGraphResourceId viewsId = m_resolveNode->getRenderGraphResourceIdForSlot(RESOLVE_SLOT_VIEWS);
		m_views = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(viewsId).resourceUsage, VIEWS_SIZE), "Realtime Shadow Frame Views");
		graph->setRenderGraphResourceBuffer(viewsId, m_views);
		RenderGraphResourceId frameStatesId = m_resolveNode->getRenderGraphResourceIdForSlot(RESOLVE_SLOT_FRAME_STATES);
		m_frameStates = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(frameStatesId).resourceUsage, STATES_SIZE), "Realtime Shadow Frame Pose States");
		graph->setRenderGraphResourceBuffer(frameStatesId, m_frameStates);
	}

	void ShadowPoseStage::shutdown()
	{
		m_resolvePass.deinit();
		m_commitPass.deinit();
		for (BufferHandle* buffer : { &m_poses, &m_poseStates })
		{
			if (*buffer != YAPT_NULL_HANDLE)
			{
				Gfx::destroyBuffer(getRenderer()->getGfxHandle(), *buffer);
				*buffer = YAPT_NULL_HANDLE;
			}
		}
	}

	JobHandle ShadowPoseStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ShadowPoseStage::update(const UpdateData& data)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderGraph* graph = getGraph();

		m_pushConstants.cameraPositionWS[0] = m_cameraPosition.x;
		m_pushConstants.cameraPositionWS[1] = m_cameraPosition.y;
		m_pushConstants.cameraPositionWS[2] = m_cameraPosition.z;
		m_pushConstants.frameIndex = (uint32_t)getRenderer()->getFrameIndex();
		m_pushConstants.viewCount = m_shadowViews->getViewCount();
		m_pushConstants.reset = m_needsReset ? 1 : 0;
		//without views nothing runs, the buffers stay as they are
		m_needsReset = m_needsReset && m_pushConstants.viewCount == 0;

		BufferViewHandle lightPoses = m_shadowViews->getViewsView();
		BufferViewHandle views = getViewsView(gfx, m_views);
		BufferViewHandle poses = getViewsView(gfx, m_poses);
		BufferViewHandle poseStates = getRawView(gfx, m_poseStates);
		BufferViewHandle frameStates = getRawView(gfx, m_frameStates);
		BufferViewHandle headers = getRawView(gfx, graph->getBufferFromNodeSlot(m_commitNode->getSortedIndex(), COMMIT_SLOT_HEADERS));
		BufferViewHandle scratch = getRawView(gfx, graph->getBufferFromNodeSlot(m_commitNode->getSortedIndex(), COMMIT_SLOT_SCRATCH));
		BufferViewHandle allocState = getRawView(gfx, graph->getBufferFromNodeSlot(m_commitNode->getSortedIndex(), COMMIT_SLOT_ALLOC_STATE));
		{
			DescriptorSetUpdate updates[] = {
				{32, 0, 1, DescriptorPtr(&headers)},
				{60, 0, 1, DescriptorPtr(&lightPoses)},
				{61, 0, 1, DescriptorPtr(&views)},
				{62, 0, 1, DescriptorPtr(&poses)},
				{63, 0, 1, DescriptorPtr(&poseStates)},
				{64, 0, 1, DescriptorPtr(&frameStates)}
			};
			m_resolvePass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			DescriptorSetUpdate updates[] = {
				{28, 0, 1, DescriptorPtr(&views)},
				{32, 0, 1, DescriptorPtr(&headers)},
				{36, 0, 1, DescriptorPtr(&allocState)},
				{38, 0, 1, DescriptorPtr(&scratch)},
				{59, 0, 1, DescriptorPtr(&frameStates)},
				{60, 0, 1, DescriptorPtr(&lightPoses)},
				{62, 0, 1, DescriptorPtr(&poses)},
				{63, 0, 1, DescriptorPtr(&poseStates)}
			};
			m_commitPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		return {};
	}

	void ShadowPoseStage::execute(PostProcessComputePassUtility& pass, uint32_t groupCount, const RenderGraphNodeExecutionContext& execContext)
	{
		if (groupCount == 0)
		{
			return;
		}
		pass.bindForDispatch(execContext.cmdBuffer);
		pass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, groupCount, 1, 1);
	}

	RenderStageConnection ShadowPoseStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_TO_REQUESTS:
			conn = { m_resolveNode, RESOLVE_SLOT_HEADERS };
			break;
		case SHADOWPOSE_STAGE_CONNECTION_VIEWS:
			conn = { m_resolveNode, RESOLVE_SLOT_VIEWS };
			break;
		case SHADOWPOSE_STAGE_CONNECTION_POSE_STATES:
			conn = { m_resolveNode, RESOLVE_SLOT_FRAME_STATES };
			break;
		case SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS:
			conn = { m_commitNode, COMMIT_SLOT_HEADERS };
			break;
		case SHADOWPOSE_STAGE_CONNECTION_POSE_STATES_COMMITTED:
			conn = { m_commitNode, COMMIT_SLOT_POSE_STATES };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void ShadowPoseStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_IN:
			getGraph()->createEdge(connection.node, connection.slot, m_resolveNode, RESOLVE_SLOT_HEADERS);
			break;
		case SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_ALLOCATED:
			getGraph()->createEdge(connection.node, connection.slot, m_commitNode, COMMIT_SLOT_HEADERS);
			break;
		case SHADOWPOSE_STAGE_CONNECTION_TILE_SCRATCH:
			getGraph()->createEdge(connection.node, connection.slot, m_commitNode, COMMIT_SLOT_SCRATCH);
			break;
		case SHADOWPOSE_STAGE_CONNECTION_ALLOC_STATE:
			getGraph()->createEdge(connection.node, connection.slot, m_commitNode, COMMIT_SLOT_ALLOC_STATE);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
