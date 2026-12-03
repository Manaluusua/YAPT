#include <Renderer/Shared/RenderPipeline/InstanceCullEntriesStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneInstanceData.h>
#include <Renderer/Shared/BindlessMeshManager.h>

namespace YAPT
{
	namespace
	{
		const uint32_t MIN_CAPACITY = 1024;
	}

	InstanceCullEntriesStage::InstanceCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr)
		:m_instanceData(instanceData),
		m_meshMngr(meshMngr),
		m_node(nullptr),
		m_entries(YAPT_NULL_HANDLE),
		m_capacity(0),
		m_instanceCount(0)
	{

	}

	InstanceCullEntriesStage::~InstanceCullEntriesStage()
	{

	}

	void InstanceCullEntriesStage::initialize(const InitializeData& data)
	{
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("buildInstanceCullEntries"));
		m_pass.createPipelineState();
		m_constants.init(data.pipelineLifetimeResources, "Instance Cull Entries Constants");
	}

	void InstanceCullEntriesStage::createNodes()
	{
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)}
		};
		m_node = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<InstanceCullEntriesStage*>(usrData)->execute(execContext);
			},
			this, "instanceCullEntriesNode");
	}

	void InstanceCullEntriesStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		//the usage can change with what the graph connects to the entries, so they are recreated with the new graph
		if (m_entries != YAPT_NULL_HANDLE)
		{
			Gfx::destroyBuffer(getRenderer()->getGfxHandle(), m_entries);
			m_entries = YAPT_NULL_HANDLE;
		}
		ensureCapacity(max(m_instanceCount, MIN_CAPACITY));
	}

	void InstanceCullEntriesStage::ensureCapacity(uint32_t instanceCount)
	{
		if (m_entries != YAPT_NULL_HANDLE && instanceCount <= m_capacity)
		{
			return;
		}

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		if (m_entries != YAPT_NULL_HANDLE)
		{
			Gfx::destroyBuffer(gfx, m_entries);
		}

		uint32_t capacity = max(m_capacity, MIN_CAPACITY);
		while (capacity < instanceCount)
		{
			capacity *= 2;
		}

		RenderGraphResourceId id = m_node->getRenderGraphResourceIdForSlot(0);
		BufferDesc desc(getGraph()->getRenderGraphResourceDescription(id).resourceUsage, size_t(capacity) * CULL_ENTRY_SIZE_IN_BYTES);
		m_entries = Gfx::createBuffer(gfx, desc, ResourceStateDescription::defaultInitialResourceState(), "Instance Cull Entries");
		m_capacity = capacity;
		getGraph()->setRenderGraphResourceBuffer(id, m_entries);
	}

	void InstanceCullEntriesStage::shutdown()
	{
		m_pass.deinit();
		if (m_entries != YAPT_NULL_HANDLE)
		{
			Gfx::destroyBuffer(getRenderer()->getGfxHandle(), m_entries);
			m_entries = YAPT_NULL_HANDLE;
		}
	}

	void InstanceCullEntriesStage::setInstanceCount(uint32_t instanceCount)
	{
		m_instanceCount = instanceCount;
	}

	JobHandle InstanceCullEntriesStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle InstanceCullEntriesStage::update(const UpdateData& data)
	{
		ensureCapacity(m_instanceCount);

		Constants* constants = m_constants.getData();
		constants->instanceCount = m_instanceCount;
		constants->mask = CULL_MASK_VISIBLE | CULL_MASK_CAST_SHADOW | CULL_MASK_RECEIVE_SHADOW;
		m_constants.flush();

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BufferViewDesc entriesDesc;
		entriesDesc.structureStrideInBytes = CULL_ENTRY_SIZE_IN_BYTES;
		BufferViewHandle entriesView = Gfx::getBufferView(gfx, m_entries, entriesDesc);
		BufferViewHandle transforms = m_instanceData->getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_instanceData->getMaterialAndMeshIndicesBufferView();
		BufferViewHandle meshEntries = m_meshMngr->getBufferViewHandle();

		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(m_constants.getViewPtr())},
			{1, 0, 1, DescriptorPtr(&entriesView)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{7, 0, 1, DescriptorPtr(&meshEntries)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		return {};
	}

	void InstanceCullEntriesStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		uint32_t groups = (m_instanceCount + CULL_THREADGROUP_SIZE - 1) / CULL_THREADGROUP_SIZE;
		if (groups > 0)
		{
			m_pass.dispatch(execContext.cmdBuffer, groups, 1, 1);
		}
	}

	RenderStageConnection InstanceCullEntriesStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case INSTANCECULLENTRIES_STAGE_CONNECTION_ENTRIES:
			conn = { m_node, 0 };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void InstanceCullEntriesStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		assert(false && "InstanceCullEntriesStage accepts nothing as input!");
	}

	InstanceCullEntriesStage* createInstanceCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr)
	{
		return new InstanceCullEntriesStage(instanceData, meshMngr);
	}
}
