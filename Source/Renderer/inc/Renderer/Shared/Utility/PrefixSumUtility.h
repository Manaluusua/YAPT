#pragma once

#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class CRenderer;
	class ComputeNode;
	class RenderGraph;
	class RenderResourcesPool;

	struct PrefixSumDesc
	{
		const char* name; //of the nodes and buffers, copied
		uint32_t maxCount; //most uints summed
		bool inclusive; //a value's sum includes the value itself
		bool inPlace; //the sums replace the values: one buffer, the VALUES input is the SUMS output too
		bool gpuCount; //the number of values is read from a uint on the GPU, still at most update's count
	};

	//prefix sums of a uint buffer on the GPU, owned and driven by a stage: initialize, createNodes, onRenderGraphCompiled, update and
	//shutdown go into the stage's functions of the same names. The passes are compute nodes in the stage's graph, which the stage
	//connects through getInput and getOutput like its own: one node up to PREFIX_SUM_BLOCK_SIZE values, three above.
	//Every slot is a read write storage buffer
	class PrefixSumUtility
	{
	public:

		enum Connection
		{
			CONNECTION_VALUES, //input
			CONNECTION_COUNT, //input, with gpuCount
			CONNECTION_SUMS //output. Without inPlace the owner sets the buffer of the output's resource
		};

		RENDERER_MODULE_INTERFACE PrefixSumUtility();
		RENDERER_MODULE_INTERFACE ~PrefixSumUtility();
		YAPT_NOCOPY(PrefixSumUtility);

		RENDERER_MODULE_INTERFACE void initialize(CRenderer* renderer, const PrefixSumDesc& desc);
		RENDERER_MODULE_INTERFACE void createNodes(RenderGraph* graph);
		RENDERER_MODULE_INTERFACE void onRenderGraphCompiled(RenderResourcesPool* renderGraphLifetimeResources);
		//offsets in bytes into the connected buffers. Entries from count (clamped to maxCount) on are left alone
		RENDERER_MODULE_INTERFACE void update(uint32_t count, uint32_t valuesOffset, uint32_t sumsOffset, uint32_t countOffset = 0);
		RENDERER_MODULE_INTERFACE void shutdown();

		RENDERER_MODULE_INTERFACE RenderStageConnection getInput(Connection connection) const;
		RENDERER_MODULE_INTERFACE RenderStageConnection getOutput(Connection connection) const;

	private:

		//keep in sync with common/prefixSum.comp
		struct PushConstants
		{
			uint32_t count;
			uint32_t flags;
			uint32_t blockCount;
			uint32_t valuesOffset;
			uint32_t sumsOffset;
			uint32_t countOffset;
			uint32_t pad[2];
		};

		enum Pass
		{
			PASS_SINGLE_BLOCK,
			PASS_REDUCE_BLOCKS,
			PASS_SCAN_BLOCK_SUMS,
			PASS_SCAN_BLOCKS,
			PASS_COUNT
		};

		static constexpr size_t INVALID_SLOT = ~size_t(0);

		struct PassSlots
		{
			size_t values;
			size_t sums;
			size_t count;
			size_t blockSums;
		};

		bool usesSingleBlock() const;
		void createNode(RenderGraph* graph, Pass pass, bool values, bool sums, bool blockSums);
		void execute(Pass pass, CommandBufferHandle commandBuffer);
		BufferHandle getSlotBuffer(Pass pass, size_t slot) const;

		CRenderer* m_renderer;
		RenderGraph* m_graph;
		PrefixSumDesc m_desc;
		char m_name[64];
		PostProcessComputePassUtility m_passes[PASS_COUNT];
		ComputeNode* m_nodes[PASS_COUNT];
		PassSlots m_slots[PASS_COUNT];
		BufferHandle m_blockSums;
		PushConstants m_pushConstants;
	};
}
