#pragma once

#include <Gfx/RenderGraph/RenderGraphImpl.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>
#include <Gfx/Dx12/DescriptorHeapAllocatorDx12.h>

namespace YAPT
{
	class RenderNodeDx12;
	class ComputeNodeDx12;
	class RaytraceNodeDx12;
	class DescriptorHeapDx12;
	class RenderGraphDx12 final : public RenderGraphImpl 
	{
	public:
		RenderGraphDx12(GfxApiHandle h);
		virtual ~RenderGraphDx12() override;

	private:
		
		struct ResourceSlotBarrierDescription
		{
			//pregenerated barriers for a resource that is bound to this slot (these are generated before any knowledge of the exact resource and the number of them)
			std::vector<D3D12_RESOURCE_BARRIER> preGeneratedBeforeBarriersPerResource;
			std::vector<D3D12_RESOURCE_BARRIER> preGeneratedAfterBarriersPerResource;

			//actual barriers generated for the resource in slot. Note that there might be more than 1 resource in this slot, so the number of these barriers can be more than the pregenerated one.
			std::vector<D3D12_RESOURCE_BARRIER> currentBeforeBarriers;
			std::vector<D3D12_RESOURCE_BARRIER> currentAfterBarriers;

			size_t numberOfTransitionBarriers;
			D3D12_RESOURCE_STATES transitionedToState; //state transitioned to, redundantly stated here
			bool hasUavBarrier;

			//subresources no earlier slot in the graph uses, they are transitioned from the state the bound resource enters the graph in
			std::vector<size_t> firstUsedSubResources;
			bool isFirstUsageForFullResource;
		};

		struct GeneralPerResourceTransitionInformation
		{
			std::vector<D3D12_RESOURCE_STATES> lastSubResourceStates;
			std::vector<bool> subResourceUsedInGraph;
			bool allSubResourcesShareLastState;
		};

		struct BarriersPerNode
		{
			std::vector<ResourceSlotBarrierDescription> perSlotDesc;
		};

		virtual void resolveGraphDependenciesInternal() override;
		virtual RenderNode* createRenderNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) final;
		virtual ComputeNode* createComputeNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) final;
		virtual RaytraceNode* createRayTraceNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) final;
		virtual SwapChainNode* createSwapChainNodeInternal(const char* name) final;
		virtual void executeNodesInternal(RenderGraphNode** nodes, size_t nodeCount, const RenderGraphNodeExecutionContext& context) final;
		virtual GpuTimerId beginNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd) final;
		virtual void endNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd, GpuTimerId timer) final;

		virtual void resolveResourcesBoundInternal(RenderGraphResourceId id) final;
		virtual void resolveResourcesEnteringGraphInternal(RenderGraphResourceId id) final;
		virtual void setResourcesStateAfterGraphInternal(RenderGraphResourceId id) final;

		void updateBarriersForResource(RenderGraphResourceId id, size_t numberOfResourcesBound, bool onlyFirstUsage);

		void issuePreBarriers(size_t nodeIndex, CommandBufferHandleDx12* buffer);
		void issuePostBarriers(size_t nodeIndex, CommandBufferHandleDx12* buffer);

		void prepareNodeExecution(RenderNodeDx12* node, const RenderGraphNodeExecutionContext& context);
		void prepareNodeExecution(ComputeNodeDx12* node, const RenderGraphNodeExecutionContext& context);
		void prepareNodeExecution(RaytraceNodeDx12* node, const RenderGraphNodeExecutionContext& context);

		void handleClears(RenderGraphNode* node, const RenderGraphNodeExecutionContext& context);
		void discardTargetIfContentsNotNeeded(RenderNodeDx12* node, size_t slot, GraphicsCommandListDx12* cmdList);

		static void appendBarriersForFirstUseInGraph(const ResourceStateTrackerDx12& stateTracker, ID3D12Resource* resource, ResourceSlotBarrierDescription& slotDesc);

		void createRenderTargetResources();

		void generateBarriers();
		void mergeReadOnlyStates();
		void generateSplitBarriers();

		static D3D12_RESOURCE_STATES getD3D12StateFromResourceUsage(const RenderGraphResourceUsage& usage);
		static D3D12_RESOURCE_STATES getD3D12StateFromResourceUsage(const ResourceStateDescription& previousState);
		static bool isUsingFullResource(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& to);
		static void calcUsedSubresourceIndices(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& usage, size_t* indicesOut);

		const bool useSplitBarriers = false;

		std::vector<BarriersPerNode> m_barriers;
		std::vector<GeneralPerResourceTransitionInformation> m_perResourceBarrierInfo;

		DescriptorHeapDx12* m_rtvHeap;
		DescriptorHeapDx12* m_dsvHeap;
		size_t m_rtvHeapCapacity;
		size_t m_dsvHeapCapacity;

		std::vector<size_t> m_scratchSubResourceIndices;
		std::vector<size_t> m_scratchSubResourceIndicesToTransition;
	};
	
}