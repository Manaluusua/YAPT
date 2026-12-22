#pragma once
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Gfx/RenderGraph/RenderGraphResourceRequirements.h>
#include <Common/ChunkedArenaAllocator.h>
#include <vector>
#include <atomic>

namespace YAPT
{
	class RenderGraphImpl : public RenderGraph
	{
		friend class RenderGraphNode;
	public:
		YAPT_NOCOPY(RenderGraphImpl);

		RenderGraphImpl(GfxApiHandle h);
		virtual ~RenderGraphImpl();

		RenderNode* createRenderNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name) override;
		ComputeNode* createComputeNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData,  const char* name) override;
		RaytraceNode* createRayTraceNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name) override;
		GenericExecuteNode* createGenericExecuteNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name) override;

		SwapChainNode* createSwapChainNode(const char* name) override;


		bool createEdge(RenderGraphNode* fromNode, size_t fromSlot, RenderGraphNode* toNode, size_t toSlot, uint32_t toArrayOffset, uint32_t toMipOffset) override;

		RenderGraphResourceId getRenderGraphResourceIdUsedInSlot(size_t nodeIndex, size_t slot) const override;
		const RenderGraphResourceDescription& getRenderGraphResourceDescription(RenderGraphResourceId id) const override;
		void markExtraUsageFlagsForResource(RenderGraphResourceId id, ResourceUsage usage) override;
		void markSlotUsedAfterGraph(RenderGraphNode* node, size_t slot) override;


		void setRenderGraphResourceBuffers(RenderGraphResourceId id, BufferHandle* handles, size_t handleCount) override;
		void setRenderGraphResourceTextures(RenderGraphResourceId id, TextureHandle* handles, size_t handleCount) override;

		void getBuffersForResourceId(RenderGraphResourceId id, const BufferHandle*& handles, size_t& handleCount) override;
		void getTexturesForResourceId(RenderGraphResourceId id, const TextureHandle*& handles, size_t& handleCount) override;



		BufferHandle* getBuffersFromNodeSlot(size_t nodeIndex, size_t slot, size_t& countOut) override;
		TextureViewHandle* getTextureViewsFromNodeSlot(size_t nodeIndex, size_t slot, size_t& countOut) override;

		void compile() override;

		//invalidates all node/edge pointers and resource ids
		void reset() override;

		void setupScheduling(size_t numberOfCommandBuffers) override;

		size_t getNodeCount() const override { return m_nodes.size(); }
		RenderGraphNode** getNodes() override { return m_nodes.data(); }

		void prepareExecution(JobScheduler* jobScheduler) override;
		void recordCommandBuffers(const CommandBufferHandle*& buffersOut, size_t& countOut) override;
		void afterSubmit() override;

		GfxApiHandle getGfxApiHandle() const override { return m_gfxHandle; }

		bool isResourceBoundThisFrame(RenderGraphResourceId id) const override;

	protected:

		enum class BoundResourceType
		{
			UNASSIGNED,
			BUFFER,
			TEXTURE
		};

		struct RenderGraphResourceBindings
		{
			BoundResourceType type = BoundResourceType::UNASSIGNED;

			std::vector<TextureHandle> textureHandles;
			std::vector<BufferHandle> bufferHandles;
			bool boundInThisFrame = true;
		};

		struct RenderGraphResourceView
		{
			BoundResourceType type = BoundResourceType::UNASSIGNED;
			std::vector<TextureViewHandle> textureViews;
			std::vector<BufferHandle> bufferHandles;
		};

		struct RenderGraphResourceDataPerNodeSlot
		{
			std::vector<RenderGraphResourceView> resourceViewPerSlot;
		};

		struct ClearsPerNode
		{
			std::vector<size_t> slotsToClear;
		};

		struct RenderNodeSequence
		{
			size_t offset;
			size_t count;
		};

		struct ScheduledRenderNodesPerBuffer
		{
			std::vector<RenderNodeSequence> renderNodeSequence;
		};

		struct ResolveBarriersJob
		{
			std::atomic<size_t> resourceIdsResolved;
			size_t numberOfResourceIds;
			RenderGraphImpl* rg;
		};

		void registerNode(RenderGraphNode* node);
		void registerCustomNode(CustomNode* node);
		void destroyNodesAndEdges();

		ChunkedArenaAllocator& getArena() { return m_graphArena; }
		template<typename T>
		void* allocateNodeMemory() { return m_graphArena.allocate(sizeof(T), alignof(T)); }

		enum class ExecutionPhase
		{
			IDLE,
			PREPARED,
			RECORDED
		};

		virtual void createNodeSchedule();
		virtual void afterPrepareExecution() {};
		virtual void beginExecution();
		virtual void endExecution();
		virtual void afterRenderGraphSubmit();

		//sanity checks
		bool containsRenderTargets(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions);
		bool isEdgeValid(RenderGraphNode* fromNode, size_t fromSlot, RenderGraphNode* toNode, size_t toSlot, size_t toArrayOffset, size_t toMipOffset);
		bool areRenderGraphNodeDefinitionsSane(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions);

		//implemented in derived
		virtual void resolveGraphDependenciesInternal() = 0;
		virtual void executeNodesInternal(RenderGraphNode** nodes, size_t nodeCount, const RenderGraphNodeExecutionContext& context) = 0;
		virtual RenderNode* createRenderNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) = 0;
		virtual ComputeNode* createComputeNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) = 0;
		virtual RaytraceNode* createRayTraceNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) = 0;
		virtual SwapChainNode* createSwapChainNodeInternal(const char* name) = 0;

		void createTextureViewDesc(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& usage, TextureViewDesc& textureViewDescOut);

		bool isUsingFullResource(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& to) const;

		size_t getNumberOfBoundResources(RenderGraphResourceId id) const;

		//around every node, outside of render passes: a GPU timer named after the node, the backends add their debug labels
		virtual GpuTimerId beginNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd);
		virtual void endNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd, GpuTimerId timer);
		static const char* getNodeMarkerName(const RenderGraphNode* node);

		//misc
		inline void invokeNodeCallback(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext)
		{
			node->invokeCallback(execContext);
		}
		void sortNodes();
		const ResourceStateDescription& getLastStateForResource(RenderGraphResourceId resourceId);

		void resolveResourcesBound(RenderGraphResourceId id);
		void resolveResourcesEnteringGraph(RenderGraphResourceId id);
		void setResourcesStateAfterGraph(RenderGraphResourceId id);

		virtual void resolveResourcesBoundInternal(RenderGraphResourceId id) = 0;
		virtual void resolveResourcesEnteringGraphInternal(RenderGraphResourceId id) = 0;
		virtual void setResourcesStateAfterGraphInternal(RenderGraphResourceId id) = 0;

		GfxApiHandle m_gfxHandle;

		RenderGraphResourceRequirements m_resourceRequirements;

		std::vector<ResourceStateDescription> m_lastStateInGraph;
		
		CommandBufferPoolHandle m_cmdBufferPool;
		std::vector<CommandBufferHandle> m_commandBuffersRecording;
		size_t m_numberOfCmdBuffersPerFrame;
		size_t m_cmdBufferPoolSize;
		std::vector<ScheduledRenderNodesPerBuffer> m_scheduledRenderGraphNodeGroups;

		ChunkedArenaAllocator m_graphArena;

		std::vector<RenderGraphNode*> m_nodes;
		std::vector<CustomNode*> m_customNodes;

		std::vector<size_t> m_sortScratchInputCounts;
		std::vector<RenderGraphNode*> m_sortScratchRoots;
		std::vector<RenderGraphNode*> m_sortScratchSorted;

		std::vector<RenderGraphResourceBindings> m_boundRenderGraphResources;
		std::vector<RenderGraphResourceDataPerNodeSlot> m_resourceDataPerNodeSlot;
		std::vector<ClearsPerNode> m_clearsPerNode;

		ResolveBarriersJob m_barriersJob;
		ExecutionPhase m_executionPhase;
	};
}
