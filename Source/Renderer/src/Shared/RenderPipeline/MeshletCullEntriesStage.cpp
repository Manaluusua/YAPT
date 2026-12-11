#include <Renderer/Shared/RenderPipeline/MeshletCullEntriesStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/SceneInstanceData.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Common/Logger.h>
#include <string.h>

namespace YAPT
{
	namespace
	{
		enum ResetSlots
		{
			RESET_SLOT_CHUNKS,
			RESET_SLOT_CHUNK_ARGS,
			RESET_SLOT_ENTRY_COUNT,
			RESET_SLOT_ENTRY_ARGS
		};

		enum ChunkSlots
		{
			CHUNK_SLOT_VISIBLE_INSTANCES,
			CHUNK_SLOT_VISIBLE_INSTANCES_ARGS,
			CHUNK_SLOT_CHUNKS,
			CHUNK_SLOT_CHUNK_ARGS
		};

		enum EntrySlots
		{
			ENTRY_SLOT_CHUNKS,
			ENTRY_SLOT_CHUNK_ARGS,
			ENTRY_SLOT_ENTRIES,
			ENTRY_SLOT_ENTRY_COUNT,
			ENTRY_SLOT_ENTRY_ARGS,
			ENTRY_SLOT_RECORDS
		};

		const uint32_t MIN_CAPACITY = 1024;

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}

		template<size_t N>
		ComputeNode* createNode(RenderGraph* graph, const RenderGraphNodeSlotDefinition(&slotdefs)[N], RenderGraphNodeExecutionCallback callback, void* usrData, const char* name)
		{
			return graph->createComputeNode(N, slotdefs, callback, usrData, name);
		}

		RenderGraphBufferSlotDefinition storage(AccessFlags access)
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, access, SHADERSTAGE_COMPUTE);
		}

		RenderGraphBufferSlotDefinition indirectArgs()
		{
			return RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE);
		}
	}

	MeshletCullEntriesStage::MeshletCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr)
		:m_instanceData(instanceData),
		m_meshMngr(meshMngr),
		m_resetNode(nullptr),
		m_chunkNode(nullptr),
		m_entryNode(nullptr),
		m_chunkArgs(YAPT_NULL_HANDLE),
		m_entryCount(YAPT_NULL_HANDLE),
		m_entryArgs(YAPT_NULL_HANDLE),
		m_entryCapacity(MIN_CAPACITY),
		m_grownEntryCapacity(0),
		m_chunkCapacity(0),
		m_cameraPosition(0.f),
		m_coneCullingEnabled(true),
		m_neededReadback(YAPT_NULL_HANDLE),
		m_neededFence(InvalidFenceHandle)
	{

	}

	MeshletCullEntriesStage::~MeshletCullEntriesStage()
	{

	}

	void MeshletCullEntriesStage::initialize(const InitializeData& data)
	{
		CRendererConfiguration& config = getRenderer()->getConcreteRendererConfiguration();
		m_freezeVar = config.getOptionsVariable(RVARNAME_CULLING_FREEZE);
		m_budgetVar = config.getIntVariable(RVARNAME_CULLING_MESHLET_ENTRY_BUDGET);

		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		m_resetPass.init(getRenderer(), shaders->getShaderPipeline("resetMeshletEntries"));
		m_resetPass.createPipelineState();
		m_chunkPass.init(getRenderer(), shaders->getShaderPipeline("buildMeshletChunks"));
		m_chunkPass.createPipelineState();
		m_entryPass.init(getRenderer(), shaders->getShaderPipeline("buildMeshletEntries"));
		m_entryPass.createPipelineState();

		m_constants.init(data.pipelineLifetimeResources, "Meshlet Cull Entries Constants");

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_chunks.init(gfx, "Meshlet Cull Chunks", CULL_LIST_HEADER_SIZE_IN_BYTES, CULL_MESHLET_CHUNK_SIZE_IN_BYTES, MIN_CAPACITY);
		m_entries.init(gfx, "Meshlet Cull Entries", 0, CULL_ENTRY_SIZE_IN_BYTES, MIN_CAPACITY);
		m_records.init(gfx, "Meshlet Cull Records", 0, CULL_MESHLET_RECORD_SIZE_IN_BYTES, MIN_CAPACITY);
	}

	void MeshletCullEntriesStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_WRITE) };
			m_resetNode = createNode(graph, slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<MeshletCullEntriesStage*>(usrData)->executeReset(execContext);
				}, this, "meshletCullResetNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_READ), indirectArgs(), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE) };
			m_chunkNode = createNode(graph, slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<MeshletCullEntriesStage*>(usrData)->executeChunks(execContext);
				}, this, "meshletCullChunksNode");
		}
		{
			RenderGraphNodeSlotDefinition slotdefs[] = { storage(ACCESS_FLAGS_READ), indirectArgs(), storage(ACCESS_FLAGS_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_READ_WRITE), storage(ACCESS_FLAGS_WRITE) };
			m_entryNode = createNode(graph, slotdefs, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<MeshletCullEntriesStage*>(usrData)->executeEntries(execContext);
				}, this, "meshletCullEntriesNode");
		}

		graph->createEdge(m_resetNode, RESET_SLOT_CHUNKS, m_chunkNode, CHUNK_SLOT_CHUNKS);
		graph->createEdge(m_resetNode, RESET_SLOT_CHUNK_ARGS, m_chunkNode, CHUNK_SLOT_CHUNK_ARGS);
		graph->createEdge(m_chunkNode, CHUNK_SLOT_CHUNKS, m_entryNode, ENTRY_SLOT_CHUNKS);
		graph->createEdge(m_chunkNode, CHUNK_SLOT_CHUNK_ARGS, m_entryNode, ENTRY_SLOT_CHUNK_ARGS);
		graph->createEdge(m_resetNode, RESET_SLOT_ENTRY_COUNT, m_entryNode, ENTRY_SLOT_ENTRY_COUNT);
		graph->createEdge(m_resetNode, RESET_SLOT_ENTRY_ARGS, m_entryNode, ENTRY_SLOT_ENTRY_ARGS);
	}

	void MeshletCullEntriesStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		RenderGraph* graph = getGraph();
		RenderGraphResourceId chunkArgsId = m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_CHUNK_ARGS);
		RenderGraphResourceId entryCountId = m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_ENTRY_COUNT);
		RenderGraphResourceId entryArgsId = m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_ENTRY_ARGS);
		//the culling stage reads the count back for its stats
		graph->markExtraUsageFlagsForResource(entryCountId, RESOURCE_USAGE_COPY_SOURCE);

		m_chunkArgs = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(chunkArgsId).resourceUsage, sizeof(DispatchIndirectArguments)), "Meshlet Cull Chunk Args");
		graph->setRenderGraphResourceBuffer(chunkArgsId, m_chunkArgs);
		m_entryCount = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(entryCountId).resourceUsage, CULL_ENTRY_COUNT_SIZE_IN_BYTES), "Meshlet Cull Entry Count");
		graph->setRenderGraphResourceBuffer(entryCountId, m_entryCount);
		m_entryArgs = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(graph->getRenderGraphResourceDescription(entryArgsId).resourceUsage, sizeof(DispatchIndirectArguments)), "Meshlet Cull Entry Args");
		graph->setRenderGraphResourceBuffer(entryArgsId, m_entryArgs);

		m_chunks.onRenderGraphCompiled(graph, m_resetNode->getRenderGraphResourceIdForSlot(RESET_SLOT_CHUNKS));
		m_entries.onRenderGraphCompiled(graph, m_entryNode->getRenderGraphResourceIdForSlot(ENTRY_SLOT_ENTRIES));
		m_records.onRenderGraphCompiled(graph, m_entryNode->getRenderGraphResourceIdForSlot(ENTRY_SLOT_RECORDS));
	}

	void MeshletCullEntriesStage::shutdown()
	{
		m_resetPass.deinit();
		m_chunkPass.deinit();
		m_entryPass.deinit();
		m_chunks.release();
		m_entries.release();
		m_records.release();

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		if (m_neededFence != InvalidFenceHandle)
		{
			Gfx::freeFence(gfx, m_neededFence);
			m_neededFence = InvalidFenceHandle;
		}
		if (m_neededReadback != YAPT_NULL_HANDLE)
		{
			Gfx::destroyBuffer(gfx, m_neededReadback);
			m_neededReadback = YAPT_NULL_HANDLE;
		}
	}

	void MeshletCullEntriesStage::setCapacities(uint32_t meshletCount, uint32_t chunkCount)
	{
		uint32_t budget = (uint32_t)max(m_budgetVar.get(), (int32_t)MIN_CAPACITY);
		m_entryCapacity = max(min(max(budget, m_grownEntryCapacity), meshletCount), 1u);
		m_chunkCapacity = chunkCount;
	}

	uint32_t MeshletCullEntriesStage::getEntryCapacity() const
	{
		return m_entryCapacity;
	}

	void MeshletCullEntriesStage::afterSubmit()
	{
		readBackNeededEntries();
	}

	//one readback in flight at a time, so the needed count is a few frames old
	void MeshletCullEntriesStage::readBackNeededEntries()
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		if (m_neededFence != InvalidFenceHandle)
		{
			if (Gfx::getFenceState(gfx, m_neededFence) != FenceState::Signaled)
			{
				return;
			}
			Gfx::freeFence(gfx, m_neededFence);
			m_neededFence = InvalidFenceHandle;

			uint32_t counts[2];
			memcpy(counts, Gfx::map(gfx, m_neededReadback, 0, sizeof(counts)), sizeof(counts));
			Gfx::unmap(gfx, m_neededReadback, 0, 0);

			uint32_t needed = counts[1];
			if (needed > m_entries.getCapacity())
			{
				m_grownEntryCapacity = max(m_grownEntryCapacity, needed + needed / 4);
				YAPT_LOG_WARNING("Meshlet cull entries: a frame needed %u entries but only %u fit, growing to %u", needed, m_entries.getCapacity(), m_grownEntryCapacity);
			}
		}

		if (m_neededReadback == YAPT_NULL_HANDLE)
		{
			m_neededReadback = Gfx::createBuffer(gfx, BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, CULL_ENTRY_COUNT_SIZE_IN_BYTES, MemoryType::CPU_MAPPABLE_READBACK), ResourceStateDescription::defaultInitialResourceState(), "Meshlet Cull Needed Entries Readback");
		}

		BufferReadbackDefinition copy;
		copy.src = m_entryCount;
		copy.dst = m_neededReadback;
		copy.def = { 0, 0, CULL_ENTRY_COUNT_SIZE_IN_BYTES };

		ReadbackDefinitions defs = {};
		defs.bufferReadbackDefinitions = &copy;
		defs.bufferReadbackCount = 1;

		m_neededFence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
		Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_neededFence);
	}

	void MeshletCullEntriesStage::setCameraPosition(const vec3& positionWS)
	{
		if (m_freezeVar.get() == 0)
		{
			m_cameraPosition = vec4p(positionWS, 1.f);
		}
	}

	void MeshletCullEntriesStage::setConeCullingEnabled(bool enabled)
	{
		m_coneCullingEnabled = enabled;
	}

	JobHandle MeshletCullEntriesStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle MeshletCullEntriesStage::update(const UpdateData& data)
	{
		m_chunks.ensureCapacity(m_chunkCapacity);
		m_entries.ensureCapacity(m_entryCapacity);
		m_records.ensureCapacity(m_entryCapacity);

		Constants* constants = m_constants.getData();
		constants->cameraPositionWS = m_cameraPosition;
		constants->mask = CULL_MASK_VISIBLE | CULL_MASK_CAST_SHADOW | CULL_MASK_RECEIVE_SHADOW;
		constants->entryCapacity = min(m_entries.getCapacity(), m_records.getCapacity());
		constants->chunkCapacity = m_chunks.getCapacity();
		constants->flags = m_coneCullingEnabled ? CULL_MESHLET_FLAG_CONE : 0;
		m_constants.flush();

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BufferViewHandle chunks = getRawView(gfx, m_chunks.getBuffer());
		BufferViewHandle chunkArgs = getRawView(gfx, m_chunkArgs);
		BufferViewHandle entryCount = getRawView(gfx, m_entryCount);
		BufferViewHandle entryArgs = getRawView(gfx, m_entryArgs);
		{
			DescriptorSetUpdate updates[] = {
				{2, 0, 1, DescriptorPtr(&chunks)},
				{5, 0, 1, DescriptorPtr(&chunkArgs)},
				{9, 0, 1, DescriptorPtr(&entryCount)},
				{10, 0, 1, DescriptorPtr(&entryArgs)}
			};
			m_resetPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			BufferViewHandle visibleInstances = getRawView(gfx, getGraph()->getBufferFromNodeSlot(m_chunkNode->getSortedIndex(), CHUNK_SLOT_VISIBLE_INSTANCES));
			BufferViewHandle matMeshIndices = m_instanceData->getMaterialAndMeshIndicesBufferView();
			BufferViewHandle meshEntries = m_meshMngr->getBufferViewHandle();
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_constants.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&visibleInstances)},
				{2, 0, 1, DescriptorPtr(&chunks)},
				{4, 0, 1, DescriptorPtr(&matMeshIndices)},
				{5, 0, 1, DescriptorPtr(&chunkArgs)},
				{7, 0, 1, DescriptorPtr(&meshEntries)}
			};
			m_chunkPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			BufferViewDesc entriesDesc;
			entriesDesc.structureStrideInBytes = CULL_ENTRY_SIZE_IN_BYTES;
			BufferViewHandle entries = Gfx::getBufferView(gfx, m_entries.getBuffer(), entriesDesc);
			BufferViewHandle records = getRawView(gfx, m_records.getBuffer());
			BufferViewHandle transforms = m_instanceData->getTransformsBufferView();
			BufferViewHandle meshlets = m_meshMngr->getMeshletBufferViewHandle();
			BufferViewHandle instanceFlags = m_instanceData->getFlagsBufferView();
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_constants.getViewPtr())},
				{3, 0, 1, DescriptorPtr(&transforms)},
				{6, 0, 1, DescriptorPtr(&entries)},
				{8, 0, 1, DescriptorPtr(&meshlets)},
				{9, 0, 1, DescriptorPtr(&entryCount)},
				{10, 0, 1, DescriptorPtr(&entryArgs)},
				{11, 0, 1, DescriptorPtr(&records)},
				{12, 0, 1, DescriptorPtr(&chunks)},
				{13, 0, 1, DescriptorPtr(&instanceFlags)}
			};
			m_entryPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		return {};
	}

	void MeshletCullEntriesStage::executeReset(const RenderGraphNodeExecutionContext& execContext)
	{
		m_resetPass.dispatch(execContext.cmdBuffer, 1, 1, 1);
	}

	void MeshletCullEntriesStage::executeChunks(const RenderGraphNodeExecutionContext& execContext)
	{
		BufferHandle args = getGraph()->getBufferFromNodeSlot(m_chunkNode->getSortedIndex(), CHUNK_SLOT_VISIBLE_INSTANCES_ARGS);
		m_chunkPass.dispatchIndirect(execContext.cmdBuffer, args, 0);
	}

	void MeshletCullEntriesStage::executeEntries(const RenderGraphNodeExecutionContext& execContext)
	{
		m_entryPass.dispatchIndirect(execContext.cmdBuffer, m_chunkArgs, 0);
	}

	RenderStageConnection MeshletCullEntriesStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRIES:
			conn = { m_entryNode, ENTRY_SLOT_ENTRIES };
			break;
		case MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRY_COUNT:
			conn = { m_entryNode, ENTRY_SLOT_ENTRY_COUNT };
			break;
		case MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRY_ARGS:
			conn = { m_entryNode, ENTRY_SLOT_ENTRY_ARGS };
			break;
		case MESHLETCULLENTRIES_STAGE_CONNECTION_RECORDS:
			conn = { m_entryNode, ENTRY_SLOT_RECORDS };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void MeshletCullEntriesStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case MESHLETCULLENTRIES_STAGE_CONNECTION_VISIBLE_INSTANCES:
			getGraph()->createEdge(connection.node, connection.slot, m_chunkNode, CHUNK_SLOT_VISIBLE_INSTANCES);
			break;
		case MESHLETCULLENTRIES_STAGE_CONNECTION_VISIBLE_INSTANCES_ARGS:
			getGraph()->createEdge(connection.node, connection.slot, m_chunkNode, CHUNK_SLOT_VISIBLE_INSTANCES_ARGS);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}

	MeshletCullEntriesStage* createMeshletCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr)
	{
		return new MeshletCullEntriesStage(instanceData, meshMngr);
	}
}
