#include <RealtimeRenderer/ShadowRequestStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/ShadowViewManager.h>
#include <RealtimeRenderer/ShadowPoseStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>

namespace YAPT
{
	namespace
	{
		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}
	}

	ShadowRequestStage::ShadowRequestStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, ShadowViewManager* shadowViews)
		:m_sceneResources(sceneResources),
		m_lightData(lightData),
		m_shadowViews(shadowViews),
		m_clearNode(nullptr),
		m_markTilesNode(nullptr),
		m_markPagesNode(nullptr),
		m_tileRequests(YAPT_NULL_HANDLE),
		m_pushConstants{},
		m_haveShadowViews(false),
		m_renderWidth(0),
		m_renderHeight(0)
	{

	}

	ShadowRequestStage::~ShadowRequestStage()
	{

	}

	void ShadowRequestStage::initialize(const InitializeData& data)
	{
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		m_clearPass.init(getRenderer(), shaders->getShaderPipeline("realtimeShadowClearRequests"));
		m_clearPass.createPipelineState();
		m_markTilesPass.init(getRenderer(), shaders->getShaderPipeline("realtimeShadowMarkTiles"));
		m_markTilesPass.createPipelineState();
		m_markPagesPass.init(getRenderer(), shaders->getShaderPipeline("realtimeShadowMarkPages"));
		m_markPagesPass.createPipelineState();
	}

	void ShadowRequestStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE) };
			m_clearNode = graph->createComputeNode(countOf(slotdefs), slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<ShadowRequestStage*>(usrData)->executeClear(execContext);
				},
				this, "shadowClearRequestsNode");
		}

		RenderGraphNodeSlotDefinition markSlotdefs[] =
		{
			RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE),
			RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1),
			RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE),
			RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE),
			RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE),
			RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE),
			RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE),
			RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)
		};
		m_markTilesNode = graph->createComputeNode(MARK_SLOT_TILE_HEADERS, markSlotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				ShadowRequestStage* stage = static_cast<ShadowRequestStage*>(usrData);
				stage->executeMark(stage->m_markTilesPass, execContext);
			},
			this, "shadowMarkTilesNode");
		m_markPagesNode = graph->createComputeNode(countOf(markSlotdefs), markSlotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				ShadowRequestStage* stage = static_cast<ShadowRequestStage*>(usrData);
				stage->executeMark(stage->m_markPagesPass, execContext);
			},
			this, "shadowMarkPagesNode");

		graph->createEdge(m_clearNode, 0, m_markTilesNode, MARK_SLOT_TILE_REQUESTS);
		graph->createEdge(m_markTilesNode, MARK_SLOT_TILE_REQUESTS, m_markPagesNode, MARK_SLOT_TILE_REQUESTS);
	}

	void ShadowRequestStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraphResourceId id = m_clearNode->getRenderGraphResourceIdForSlot(0);
		BufferDesc desc(getGraph()->getRenderGraphResourceDescription(id).resourceUsage, size_t(SHADOW_MAX_TILES) * SHADOW_TILE_REQUEST_SIZE_IN_BYTES);
		m_tileRequests = data.renderGraphLifetimeResources->requestBuffer(desc, "Realtime Shadow Tile Requests");
		getGraph()->setRenderGraphResourceBuffer(id, m_tileRequests);
	}

	void ShadowRequestStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;
	}

	void ShadowRequestStage::shutdown()
	{
		m_clearPass.deinit();
		m_markTilesPass.deinit();
		m_markPagesPass.deinit();
	}

	JobHandle ShadowRequestStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle ShadowRequestStage::update(const UpdateData& data)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderGraph* graph = getGraph();

		m_pushConstants.texelScale = m_shadowViews->getTexelScale();
		m_pushConstants.lightCount = m_lightData->getLightCount();
		m_pushConstants.tileCount = SHADOW_MAX_TILES;
		m_haveShadowViews = m_shadowViews->getTileCount() > 0;

		BufferViewHandle requests = getRawView(gfx, m_tileRequests);
		{
			DescriptorSetUpdate updates[] = { {31, 0, 1, DescriptorPtr(&requests)} };
			m_clearPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}

		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle lights = m_lightData->getLightsView();
		BufferViewHandle shadowViews = ShadowPoseStage::getViewsView(gfx, graph->getBufferFromNodeSlot(m_markTilesNode->getSortedIndex(), MARK_SLOT_SHADOW_VIEWS));
		BufferViewHandle poseStates = getRawView(gfx, graph->getBufferFromNodeSlot(m_markTilesNode->getSortedIndex(), MARK_SLOT_POSE_STATES));
		BufferViewHandle lightShadowViews = m_shadowViews->getLightViewsView();
		BufferViewHandle tileHeaders = getRawView(gfx, graph->getBufferFromNodeSlot(m_markPagesNode->getSortedIndex(), MARK_SLOT_TILE_HEADERS));
		PostProcessComputePassUtility* passes[] = { &m_markTilesPass, &m_markPagesPass };
		ComputeNode* nodes[] = { m_markTilesNode, m_markPagesNode };
		for (size_t i = 0; i < 2; ++i)
		{
			size_t nodeIndex = nodes[i]->getSortedIndex();
			TextureViewHandle depth = graph->getTextureViewFromNodeSlot(nodeIndex, MARK_SLOT_DEPTH);
			BufferViewHandle visibleLights = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, MARK_SLOT_VISIBLE_LIGHTS));
			BufferViewHandle lightGrid = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, MARK_SLOT_LIGHT_GRID));
			BufferViewHandle allocState = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, MARK_SLOT_ALLOC_STATE));
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(&viewConstants)},
				{1, 0, 1, DescriptorPtr(&depth)},
				{5, 0, 1, DescriptorPtr(&lights)},
				{27, 0, 1, DescriptorPtr(&visibleLights)},
				{28, 0, 1, DescriptorPtr(&shadowViews)},
				{29, 0, 1, DescriptorPtr(&lightShadowViews)},
				{31, 0, 1, DescriptorPtr(&requests)},
				{36, 0, 1, DescriptorPtr(&allocState)},
				{58, 0, 1, DescriptorPtr(&lightGrid)},
				{59, 0, 1, DescriptorPtr(&poseStates)},
				{32, 0, 1, DescriptorPtr(&tileHeaders)}
			};
			passes[i]->reserveAndUpdateDescriptorSet(0, updates, nodes[i] == m_markPagesNode ? countOf(updates) : countOf(updates) - 1);
		}
		return {};
	}

	void ShadowRequestStage::executeClear(const RenderGraphNodeExecutionContext& execContext)
	{
		uint32_t groups = (m_pushConstants.tileCount + SHADOW_TILE_GROUP_SIZE - 1) / SHADOW_TILE_GROUP_SIZE;
		m_clearPass.bindForDispatch(execContext.cmdBuffer);
		m_clearPass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, groups, 1, 1);
	}

	void ShadowRequestStage::executeMark(PostProcessComputePassUtility& pass, const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_haveShadowViews || m_pushConstants.lightCount == 0)
		{
			return;
		}
		uint32_t groupsX = (m_renderWidth + SHADOW_MARK_GROUP_SIZE - 1) / SHADOW_MARK_GROUP_SIZE;
		uint32_t groupsY = (m_renderHeight + SHADOW_MARK_GROUP_SIZE - 1) / SHADOW_MARK_GROUP_SIZE;
		pass.bindForDispatch(execContext.cmdBuffer);
		pass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, groupsX, groupsY, 1);
	}

	RenderStageConnection ShadowRequestStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case SHADOWREQUEST_STAGE_CONNECTION_TILE_REQUESTS:
			conn = { m_markPagesNode, MARK_SLOT_TILE_REQUESTS };
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_TILE_HEADERS:
			conn = { m_markPagesNode, MARK_SLOT_TILE_HEADERS };
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_ALLOC_STATE:
			conn = { m_markPagesNode, MARK_SLOT_ALLOC_STATE };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void ShadowRequestStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		RenderGraph* graph = getGraph();
		switch (id)
		{
		case SHADOWREQUEST_STAGE_CONNECTION_DEPTH:
			graph->createEdge(connection.node, connection.slot, m_markTilesNode, MARK_SLOT_DEPTH);
			graph->createEdge(connection.node, connection.slot, m_markPagesNode, MARK_SLOT_DEPTH);
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_VISIBLE_LIGHTS:
			graph->createEdge(connection.node, connection.slot, m_markTilesNode, MARK_SLOT_VISIBLE_LIGHTS);
			graph->createEdge(connection.node, connection.slot, m_markPagesNode, MARK_SLOT_VISIBLE_LIGHTS);
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_LIGHT_GRID:
			graph->createEdge(connection.node, connection.slot, m_markTilesNode, MARK_SLOT_LIGHT_GRID);
			graph->createEdge(connection.node, connection.slot, m_markPagesNode, MARK_SLOT_LIGHT_GRID);
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_TILE_HEADERS:
			graph->createEdge(connection.node, connection.slot, m_markPagesNode, MARK_SLOT_TILE_HEADERS);
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_ALLOC_STATE:
			graph->createEdge(connection.node, connection.slot, m_markTilesNode, MARK_SLOT_ALLOC_STATE);
			graph->createEdge(connection.node, connection.slot, m_markPagesNode, MARK_SLOT_ALLOC_STATE);
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_SHADOW_VIEWS:
			graph->createEdge(connection.node, connection.slot, m_markTilesNode, MARK_SLOT_SHADOW_VIEWS);
			graph->createEdge(connection.node, connection.slot, m_markPagesNode, MARK_SLOT_SHADOW_VIEWS);
			break;
		case SHADOWREQUEST_STAGE_CONNECTION_POSE_STATES:
			graph->createEdge(connection.node, connection.slot, m_markTilesNode, MARK_SLOT_POSE_STATES);
			graph->createEdge(connection.node, connection.slot, m_markPagesNode, MARK_SLOT_POSE_STATES);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
