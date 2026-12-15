#include <Renderer/Shared/Utility/PrefixSumUtility.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <prefixSumTypes.h>
#include <stdio.h>

namespace YAPT
{
	namespace
	{
		const char* const PIPELINE_NAMES[] = { "prefixSumSingleBlock", "prefixSumReduceBlocks", "prefixSumScanBlockSums", "prefixSumScanBlocks" };
		const char* const PASS_NAMES[] = { "SingleBlock", "ReduceBlocks", "ScanBlockSums", "ScanBlocks" };

		uint32_t getBlockCount(uint32_t count)
		{
			return (count + PREFIX_SUM_BLOCK_SIZE - 1) / PREFIX_SUM_BLOCK_SIZE;
		}

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}
	}

	PrefixSumUtility::PrefixSumUtility()
		:m_renderer(nullptr),
		m_graph(nullptr),
		m_desc{},
		m_name{},
		m_blockSums(YAPT_NULL_HANDLE),
		m_pushConstants{}
	{
		for (size_t i = 0; i < PASS_COUNT; ++i)
		{
			m_nodes[i] = nullptr;
			m_slots[i] = { INVALID_SLOT, INVALID_SLOT, INVALID_SLOT, INVALID_SLOT };
		}
	}

	PrefixSumUtility::~PrefixSumUtility()
	{

	}

	bool PrefixSumUtility::usesSingleBlock() const
	{
		return m_desc.maxCount <= PREFIX_SUM_BLOCK_SIZE;
	}

	void PrefixSumUtility::initialize(CRenderer* renderer, const PrefixSumDesc& desc)
	{
		assert(desc.maxCount > 0);
		m_renderer = renderer;
		m_desc = desc;
		snprintf(m_name, sizeof(m_name), "%s", desc.name);
		m_desc.name = m_name;
		for (size_t i = 0; i < PASS_COUNT; ++i)
		{
			if ((i == PASS_SINGLE_BLOCK) == usesSingleBlock())
			{
				m_passes[i].init(renderer, renderer->getShaderLibrary()->getShaderPipeline(PIPELINE_NAMES[i]));
				m_passes[i].createPipelineState();
			}
		}
	}

	void PrefixSumUtility::shutdown()
	{
		for (PostProcessComputePassUtility& pass : m_passes)
		{
			pass.deinit();
		}
	}

	void PrefixSumUtility::createNode(RenderGraph* graph, Pass pass, bool values, bool sums, bool blockSums)
	{
		const RenderGraphNodeExecutionCallback callbacks[PASS_COUNT] =
		{
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<PrefixSumUtility*>(usrData)->execute(PASS_SINGLE_BLOCK, execContext.cmdBuffer); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<PrefixSumUtility*>(usrData)->execute(PASS_REDUCE_BLOCKS, execContext.cmdBuffer); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<PrefixSumUtility*>(usrData)->execute(PASS_SCAN_BLOCK_SUMS, execContext.cmdBuffer); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<PrefixSumUtility*>(usrData)->execute(PASS_SCAN_BLOCKS, execContext.cmdBuffer); }
		};

		size_t slotCount = 0;
		PassSlots& slots = m_slots[pass];
		slots.values = values ? slotCount++ : INVALID_SLOT;
		slots.sums = sums && !m_desc.inPlace ? slotCount++ : INVALID_SLOT;
		slots.count = values && m_desc.gpuCount ? slotCount++ : INVALID_SLOT;
		slots.blockSums = blockSums ? slotCount++ : INVALID_SLOT;

		const RenderGraphBufferSlotDefinition storage(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE);
		const RenderGraphNodeSlotDefinition slotdefs[] = { storage, storage, storage, storage };
		char name[96];
		snprintf(name, sizeof(name), "%s%sNode", m_name, PASS_NAMES[pass]);
		m_nodes[pass] = graph->createComputeNode(slotCount, slotdefs, callbacks[pass], this, name);
	}

	void PrefixSumUtility::createNodes(RenderGraph* graph)
	{
		m_graph = graph;
		for (ComputeNode*& node : m_nodes)
		{
			node = nullptr;
		}
		if (usesSingleBlock())
		{
			createNode(graph, PASS_SINGLE_BLOCK, true, true, false);
			return;
		}

		createNode(graph, PASS_REDUCE_BLOCKS, true, false, true);
		createNode(graph, PASS_SCAN_BLOCK_SUMS, false, false, true);
		createNode(graph, PASS_SCAN_BLOCKS, true, true, true);
		graph->createEdge(m_nodes[PASS_REDUCE_BLOCKS], m_slots[PASS_REDUCE_BLOCKS].blockSums, m_nodes[PASS_SCAN_BLOCK_SUMS], m_slots[PASS_SCAN_BLOCK_SUMS].blockSums);
		graph->createEdge(m_nodes[PASS_SCAN_BLOCK_SUMS], m_slots[PASS_SCAN_BLOCK_SUMS].blockSums, m_nodes[PASS_SCAN_BLOCKS], m_slots[PASS_SCAN_BLOCKS].blockSums);
		graph->createEdge(m_nodes[PASS_REDUCE_BLOCKS], m_slots[PASS_REDUCE_BLOCKS].values, m_nodes[PASS_SCAN_BLOCKS], m_slots[PASS_SCAN_BLOCKS].values);
		if (m_desc.gpuCount)
		{
			graph->createEdge(m_nodes[PASS_REDUCE_BLOCKS], m_slots[PASS_REDUCE_BLOCKS].count, m_nodes[PASS_SCAN_BLOCKS], m_slots[PASS_SCAN_BLOCKS].count);
		}
	}

	void PrefixSumUtility::onRenderGraphCompiled(RenderResourcesPool* renderGraphLifetimeResources)
	{
		if (usesSingleBlock())
		{
			return;
		}
		char name[96];
		snprintf(name, sizeof(name), "%s Block Sums", m_name);
		RenderGraphResourceId id = m_nodes[PASS_REDUCE_BLOCKS]->getRenderGraphResourceIdForSlot(m_slots[PASS_REDUCE_BLOCKS].blockSums);
		m_blockSums = renderGraphLifetimeResources->requestBuffer(BufferDesc(m_graph->getRenderGraphResourceDescription(id).resourceUsage, size_t(getBlockCount(m_desc.maxCount)) * sizeof(uint32_t)), name);
		m_graph->setRenderGraphResourceBuffer(id, m_blockSums);
	}

	BufferHandle PrefixSumUtility::getSlotBuffer(Pass pass, size_t slot) const
	{
		return m_graph->getBufferFromNodeSlot(m_nodes[pass]->getSortedIndex(), slot);
	}

	void PrefixSumUtility::update(uint32_t count, uint32_t valuesOffset, uint32_t sumsOffset, uint32_t countOffset)
	{
		GfxApiHandle gfx = m_renderer->getGfxHandle();
		m_pushConstants.count = min(count, m_desc.maxCount);
		m_pushConstants.flags = (m_desc.inclusive ? PREFIX_SUM_FLAG_INCLUSIVE : 0u) | (m_desc.gpuCount ? PREFIX_SUM_FLAG_GPU_COUNT : 0u);
		m_pushConstants.blockCount = getBlockCount(m_pushConstants.count);
		m_pushConstants.valuesOffset = valuesOffset;
		m_pushConstants.sumsOffset = sumsOffset;
		m_pushConstants.countOffset = countOffset;

		for (size_t i = 0; i < PASS_COUNT; ++i)
		{
			if (m_nodes[i] == nullptr)
			{
				continue;
			}
			Pass pass = (Pass)i;
			const PassSlots& slots = m_slots[i];
			DescriptorSetUpdate updates[4];
			uint32_t updateCount = 0;
			BufferViewHandle values = YAPT_NULL_HANDLE;
			BufferViewHandle sums = YAPT_NULL_HANDLE;
			BufferViewHandle countView = YAPT_NULL_HANDLE;
			BufferViewHandle blockSums = YAPT_NULL_HANDLE;
			if (slots.values != INVALID_SLOT)
			{
				values = getRawView(gfx, getSlotBuffer(pass, slots.values));
				updates[updateCount++] = { 0, 0, 1, DescriptorPtr(&values) };
				//the shader declares the count either way, without one it is never read
				countView = slots.count != INVALID_SLOT ? getRawView(gfx, getSlotBuffer(pass, slots.count)) : values;
				updates[updateCount++] = { 2, 0, 1, DescriptorPtr(&countView) };
			}
			if (pass == PASS_SINGLE_BLOCK || pass == PASS_SCAN_BLOCKS)
			{
				sums = slots.sums != INVALID_SLOT ? getRawView(gfx, getSlotBuffer(pass, slots.sums)) : values;
				updates[updateCount++] = { 1, 0, 1, DescriptorPtr(&sums) };
			}
			if (slots.blockSums != INVALID_SLOT)
			{
				blockSums = getRawView(gfx, m_blockSums);
				updates[updateCount++] = { 3, 0, 1, DescriptorPtr(&blockSums) };
			}
			m_passes[i].reserveAndUpdateDescriptorSet(0, updates, updateCount);
		}
	}

	void PrefixSumUtility::execute(Pass pass, CommandBufferHandle commandBuffer)
	{
		if (m_pushConstants.count == 0)
		{
			return;
		}
		bool perBlock = pass == PASS_REDUCE_BLOCKS || pass == PASS_SCAN_BLOCKS;
		m_passes[pass].bindForDispatch(commandBuffer);
		m_passes[pass].pushConstants(commandBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(m_renderer->getGfxHandle(), commandBuffer, perBlock ? m_pushConstants.blockCount : 1, 1, 1);
	}

	RenderStageConnection PrefixSumUtility::getInput(Connection connection) const
	{
		Pass first = usesSingleBlock() ? PASS_SINGLE_BLOCK : PASS_REDUCE_BLOCKS;
		assert(connection == CONNECTION_VALUES || (connection == CONNECTION_COUNT && m_desc.gpuCount));
		return { m_nodes[first], connection == CONNECTION_VALUES ? m_slots[first].values : m_slots[first].count };
	}

	RenderStageConnection PrefixSumUtility::getOutput(Connection connection) const
	{
		Pass last = usesSingleBlock() ? PASS_SINGLE_BLOCK : PASS_SCAN_BLOCKS;
		assert(connection == CONNECTION_SUMS);
		return { m_nodes[last], m_desc.inPlace ? m_slots[last].values : m_slots[last].sums };
	}
}
