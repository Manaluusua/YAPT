#include <RealtimeRenderer/RealtimeLightGridStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/CRenderer.h>
#include <realtime/lightGridTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_GRID,
			SLOT_VISIBLE_LIGHTS
		};

		const uint32_t MIN_CAPACITY_IN_WORDS = 1024;
	}

	RealtimeLightGridStage::RealtimeLightGridStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData)
		:m_sceneResources(sceneResources),
		m_lightData(lightData),
		m_node(nullptr),
		m_pushConstants{},
		m_tilesX(0),
		m_tilesY(0)
	{

	}

	RealtimeLightGridStage::~RealtimeLightGridStage()
	{

	}

	void RealtimeLightGridStage::initialize(const InitializeData& data)
	{
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeLightGridCull"));
		m_pass.createPipelineState();
		m_grid.init(getRenderer()->getGfxHandle(), "Realtime Light Grid", 0, sizeof(uint32_t), MIN_CAPACITY_IN_WORDS);
		m_cullingVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_LIGHTS_FROXEL_CULLING);
	}

	void RealtimeLightGridStage::createNodes()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)}
		};
		m_node = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<RealtimeLightGridStage*>(usrData)->execute(execContext);
			},
			this, "realtimeLightGridNode");
	}

	void RealtimeLightGridStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_grid.onRenderGraphCompiled(getGraph(), m_node->getRenderGraphResourceIdForSlot(SLOT_GRID));
	}

	void RealtimeLightGridStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_tilesX = ((uint32_t)data.newRenderResolutionWidth + LIGHT_GRID_TILE_SIZE - 1) / LIGHT_GRID_TILE_SIZE;
		m_tilesY = ((uint32_t)data.newRenderResolutionHeight + LIGHT_GRID_TILE_SIZE - 1) / LIGHT_GRID_TILE_SIZE;
	}

	void RealtimeLightGridStage::shutdown()
	{
		m_pass.deinit();
		m_grid.release();
	}

	JobHandle RealtimeLightGridStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle RealtimeLightGridStage::update(const UpdateData& data)
	{
		m_pushConstants.lightCount = m_lightData->getLightCount();
		m_pushConstants.cull = m_cullingVar.get() != 0 ? 1 : 0;
		uint32_t wordsPerFroxel = (m_pushConstants.lightCount + LIGHT_GRID_BITS_PER_WORD - 1) / LIGHT_GRID_BITS_PER_WORD;
		m_grid.ensureCapacity(m_tilesX * m_tilesY * LIGHT_GRID_SLICES * wordsPerFroxel);

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BufferViewDesc rawDesc;
		rawDesc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle lights = m_lightData->getLightsView();
		BufferViewHandle visibleLights = Gfx::getBufferView(gfx, getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_VISIBLE_LIGHTS), rawDesc);
		BufferViewHandle grid = Gfx::getBufferView(gfx, m_grid.getBuffer(), rawDesc);

		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{5, 0, 1, DescriptorPtr(&lights)},
			{27, 0, 1, DescriptorPtr(&visibleLights)},
			{58, 0, 1, DescriptorPtr(&grid)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		return {};
	}

	void RealtimeLightGridStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_pushConstants.lightCount == 0)
		{
			return;
		}
		m_pass.bindForDispatch(execContext.cmdBuffer);
		m_pass.pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, (m_tilesX + LIGHT_GRID_GROUP_SIZE - 1) / LIGHT_GRID_GROUP_SIZE,
			(m_tilesY + LIGHT_GRID_GROUP_SIZE - 1) / LIGHT_GRID_GROUP_SIZE, (LIGHT_GRID_SLICES + LIGHT_GRID_GROUP_SIZE - 1) / LIGHT_GRID_GROUP_SIZE);
	}

	RenderStageConnection RealtimeLightGridStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case REALTIMELIGHTGRID_STAGE_CONNECTION_GRID:
			conn = { m_node, SLOT_GRID };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void RealtimeLightGridStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case REALTIMELIGHTGRID_STAGE_CONNECTION_VISIBLE_LIGHTS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBLE_LIGHTS);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
