#pragma once

#include <Gfx/RenderGraph/RenderGraphImpl.h>
#include <Gfx/Vk/QueueTransitionHelperVk.h>
#include <Common/Vector.h>

namespace YAPT
{
	class RenderNodeVk;
	class ComputeNodeVk;
	class RaytraceNodeVk;
	class DescriptorHeapVk;
	class RenderGraphVk final : public RenderGraphImpl 
	{
	public:
		RenderGraphVk(GfxApiHandle h);
		virtual ~RenderGraphVk() override;

		virtual void reset() override;

	private:
		
		enum GeneratedBarrierTypeBit
		{
			GENERATED_BARRIER_TYPE_NONE = 0,
			GENERATED_BARRIER_TYPE_IMAGE = YAPTBIT(0),
			GENERATED_BARRIER_TYPE_BUFFER = YAPTBIT(1),
			GENERATED_BARRIER_TYPE_MEMORY = YAPTBIT(2)
		};
		typedef uint8_t GeneratedBarrierTypeMask;

		struct AccessFlagsAndLayout
		{
			bool operator==(const AccessFlagsAndLayout& o)
			{
				return (access == o.access) && (layout == o.layout);
			}

			bool operator!=(const AccessFlagsAndLayout& o)
			{
				return !(*this == o);
			}
			VkAccessFlags access;
			VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
		};

		struct ResourceSlotBarrierDescription
		{
			VkPipelineStageFlags srcStages;
			VkPipelineStageFlags dstStages;

			Vector<VkMemoryBarrier> preGeneratedMemoryBarriers;
			Vector<VkBufferMemoryBarrier> preGeneratedBufferBarriers;
			Vector<VkImageMemoryBarrier> preGeneratedImageBarriers;

			Vector<VkMemoryBarrier> currentMemoryBarriers;
			Vector<VkBufferMemoryBarrier> currentBufferBarriers;
			Vector<VkImageMemoryBarrier> currentImageBarriers;

			bool hasUavBarrier;
			bool isFirstUsageForResource;
			bool hasValidBarriers;
		};
		
		struct GeneralPerResourceTransitionInformation
		{
			AccessFlagsAndLayout lastStateInGraph;
		};

		struct BarriersPerNode
		{
			Vector<ResourceSlotBarrierDescription> perSlotDesc;

			Vector<VkMemoryBarrier> memBarriersCache;
			Vector<VkBufferMemoryBarrier> bufBarriersCache;
			Vector<VkImageMemoryBarrier> imgBarriersCache;
			
		};
		
		virtual void resolveGraphDependenciesInternal() override;
		virtual RenderNode* createRenderNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) final;
		virtual ComputeNode* createComputeNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) final;
		virtual RaytraceNode* createRayTraceNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions) final;
		virtual SwapChainNode* createSwapChainNodeInternal(const char* name) final;
		virtual void executeNodesInternal(RenderGraphNode** nodes, size_t nodeCount, const RenderGraphNodeExecutionContext& context) final;
		virtual GpuTimerId beginNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd) final;
		virtual void endNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd, GpuTimerId timer) final;

		virtual void afterPrepareExecution() final;
		virtual void beginExecution() final;
		virtual void endExecution() final;
		virtual void afterRenderGraphSubmit() final;

		void resolveResourcesBoundInternal(RenderGraphResourceId id) final;
		void resolveResourcesEnteringGraphInternal(RenderGraphResourceId id) final;
		void setResourcesStateAfterGraphInternal(RenderGraphResourceId id) final;

		void updateFirstGraphUsageBarriers(RenderGraphResourceId id, size_t numberOfResourcesBound);
		void updateBarriersForResources(RenderGraphResourceId id, size_t numberOfResourcesBound);


		void issueBarriers(size_t nodeIndex, VkCommandBuffer buffer);

		void prepareNodeExecution(RenderNodeVk* node, const RenderGraphNodeExecutionContext& context);
		void prepareNodeExecution(ComputeNodeVk* node, const RenderGraphNodeExecutionContext& context);
		void prepareNodeExecution(RaytraceNodeVk* node, const RenderGraphNodeExecutionContext& context);

		void endNodeExecution(RenderNodeVk* node, const RenderGraphNodeExecutionContext& context);
		void endNodeExecution(ComputeNodeVk* node, const RenderGraphNodeExecutionContext& context);
		void endNodeExecution(RaytraceNodeVk* node, const RenderGraphNodeExecutionContext& context);

		VkFramebuffer createFrameBuffer(RenderNodeVk* node) const;
		VkRenderPass createRenderPass(RenderNode* node) const;
		//the usage of the slot's resource in the closest node before (or after) it in sorted order, nullptr if there is none
		const RenderGraphResourceUsage* findNeighbourUsage(size_t nodeIndex, size_t slotIndex, bool previous) const;
		//the shader stages and accesses that read the slot's resource after the node, until something writes it or uses it as an attachment
		void addFollowingReaders(size_t nodeIndex, size_t slotIndex, VkPipelineStageFlags& stages, VkAccessFlags& access) const;
		void fillAttachmentDescription(RenderNode* node, size_t slot, VkImageLayout initialLayout, VkImageLayout finalLayout, VkAttachmentDescription& descOut) const;

		void generateBarriersAndRenderPasses();
		void releaseRenderPassesAndFrameBuffers();

		static bool isUsingFullResource(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& to);
		static void calcUsedSubresourceIndices(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& usage, size_t* indicesOut);

		static bool getVkAccessMaskTransition(ResourceUsage usageFrom, AccessFlags accessFlagsFrom, ResourceUsage usageTo, AccessFlags accessFlagsTo, VkAccessFlags& from, VkAccessFlags& to);
		static bool getVkImageLayoutTransition(ResourceUsage usageFrom, AccessFlags accessFlagsFrom, ResourceUsage usageTo, AccessFlags accessFlagsTo, VkImageLayout& from, VkImageLayout& to);
		static VkPipelineStageFlags getPipelineStageFlags(ResourceUsage resourceUsage, AccessFlags accessFlags, ShaderStages shaderStages);

		static GeneratedBarrierTypeMask createBarrierIfRequired(ResourceDimension resDimension, ResourceFormat format, ResourceUsage usageFrom, AccessFlags accessFlagsFrom, ResourceUsage usageTo, AccessFlags accessFlagsTo,
			uint32_t arrayOffset, uint32_t mipOffset, uint32_t arrayCount, uint32_t mipCount, uint32_t srcQueueFamilyIndex, uint32_t dstQueueFamilyIndex,
			VkImageMemoryBarrier& imageBarrierOut, VkBufferMemoryBarrier& bufferBarrierOut, VkMemoryBarrier& memoryBarrier);

		static void fillImageBarrier(const AccessFlagsAndLayout& from, const AccessFlagsAndLayout& to, VkImageMemoryBarrier& barrierOut);
		static void fillBufferBarrier(const AccessFlagsAndLayout& from, const AccessFlagsAndLayout& to, VkBufferMemoryBarrier& barrierOut);
		static void fillMemoryBarrier(const AccessFlagsAndLayout& from, const AccessFlagsAndLayout& to, VkMemoryBarrier& barrierOut);

		Vector<BarriersPerNode> m_barriers;
		Vector<GeneralPerResourceTransitionInformation> m_perResourceBarrierInfo;

		Vector<VkRenderPass> m_renderPasses;
		Vector<VkFramebuffer> m_frameBuffers;

		Vector<uint32_t> m_queueFamilyIndexPerNode;

		Vector<VkImageLayout> m_scratchImageLayouts;
		QueueTransitionHelperVk m_queueTransitionHelper;


	};
	
}