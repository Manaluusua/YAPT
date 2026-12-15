#include <RealtimeRenderer/RealtimeLightCullEntriesStage.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/CRenderer.h>
#include <cullingTypes.h>

namespace YAPT
{
	namespace
	{
		const uint32_t MIN_CAPACITY = 64;
	}

	RealtimeLightCullEntriesStage::RealtimeLightCullEntriesStage(RealtimeLightData* lightData)
		:m_lightData(lightData),
		m_node(nullptr),
		m_lightCount(0)
	{

	}

	RealtimeLightCullEntriesStage::~RealtimeLightCullEntriesStage()
	{

	}

	void RealtimeLightCullEntriesStage::initialize(const InitializeData& data)
	{
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeLightCullEntries"));
		m_pass.createPipelineState();
		m_entries.init(getRenderer()->getGfxHandle(), "Realtime Light Cull Entries", 0, CULL_ENTRY_SIZE_IN_BYTES, MIN_CAPACITY);
	}

	void RealtimeLightCullEntriesStage::createNodes()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)}
		};
		m_node = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<RealtimeLightCullEntriesStage*>(usrData)->execute(execContext);
			},
			this, "realtimeLightCullEntriesNode");
	}

	void RealtimeLightCullEntriesStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_entries.onRenderGraphCompiled(getGraph(), m_node->getRenderGraphResourceIdForSlot(0));
	}

	void RealtimeLightCullEntriesStage::shutdown()
	{
		m_pass.deinit();
		m_entries.release();
	}

	JobHandle RealtimeLightCullEntriesStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle RealtimeLightCullEntriesStage::update(const UpdateData& data)
	{
		m_lightCount = m_lightData->getLightCount();
		m_entries.ensureCapacity(m_lightCount);

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BufferViewDesc entriesDesc;
		entriesDesc.structureStrideInBytes = CULL_ENTRY_SIZE_IN_BYTES;
		BufferViewHandle entriesView = Gfx::getBufferView(gfx, m_entries.getBuffer(), entriesDesc);
		BufferViewHandle lights = m_lightData->getLightsView();

		DescriptorSetUpdate updates[] = {
			{1, 0, 1, DescriptorPtr(&lights)},
			{2, 0, 1, DescriptorPtr(&entriesView)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		return {};
	}

	void RealtimeLightCullEntriesStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		uint32_t groups = (m_lightCount + CULL_THREADGROUP_SIZE - 1) / CULL_THREADGROUP_SIZE;
		if (groups == 0)
		{
			return;
		}
		PushConstants pushConstants = { m_lightCount };
		m_pass.bindForDispatch(execContext.cmdBuffer);
		m_pass.pushConstants(execContext.cmdBuffer, &pushConstants, sizeof(pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, groups, 1, 1);
	}

	RenderStageConnection RealtimeLightCullEntriesStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case REALTIMELIGHTCULLENTRIES_STAGE_CONNECTION_ENTRIES:
			conn = { m_node, 0 };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void RealtimeLightCullEntriesStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		assert(false && "RealtimeLightCullEntriesStage accepts nothing as input!");
	}
}
