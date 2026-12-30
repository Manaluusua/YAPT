#include <Gfx/Vk/RenderGraphVk.h>

#include <Gfx/Vk/RendererVk.h>
#include <Gfx/Vk/ResourceManagerVk.h>

#include <Gfx/Vk/RenderNodeVk.h>
#include <Gfx/Vk/ComputeNodeVk.h>
#include <Gfx/Vk/RaytraceNodeVk.h>
#include <Gfx/Vk/ResourceHandlesVk.h>

#include <algorithm>
#include <array>

#include <Gfx/Vk/YaptToVkConversions.h>


#if defined(DEBUG) || defined(_DEBUG) 
#define VERBOSE_BARRIER_MERGE_VK
#endif

namespace YAPT
{
	class SwapChainNodeVk : public SwapChainNode
	{
	public:

		SwapChainNodeVk(const char* name, RenderGraphImpl* graph, RenderGraphNodeSlotDefinition* definitions, size_t definitionCount)
			:SwapChainNode(name, graph, definitions, definitionCount)
		{

		}

		virtual ~SwapChainNodeVk()
		{
		}


	};

	RenderGraphVk::RenderGraphVk(GfxApiHandle h)
		:RenderGraphImpl(h)
	{
		m_queueTransitionHelper.initialize(native(h)->getDevice(), native(h)->getFramePipelineLength(), 1);
	}
	RenderGraphVk::~RenderGraphVk()
	{
		m_queueTransitionHelper.deinitialize();
		releaseRenderPassesAndFrameBuffers();
	}

	void RenderGraphVk::releaseRenderPassesAndFrameBuffers()
	{
		for (size_t i = 0; i < m_frameBuffers.size(); ++i)
		{
			if (m_frameBuffers[i] != VK_NULL_HANDLE)
			{
				native(m_gfxHandle)->getResourceManager()->deferredDestroyVkResource(m_frameBuffers[i]);
			}
		}
		m_frameBuffers.clear();

		for (size_t i = 0; i < m_renderPasses.size(); ++i)
		{
			native(m_gfxHandle)->getResourceManager()->deferredDestroyVkResource(m_renderPasses[i]);
		}
		m_renderPasses.clear();
	}

	void RenderGraphVk::reset()
	{
		RenderGraphImpl::reset();
		releaseRenderPassesAndFrameBuffers();
	}

	void RenderGraphVk::resolveGraphDependenciesInternal()
	{
		uint32_t queueFamily = native(getGfxApiHandle())->getGraphicsQueue().queueFamilyIndex;

		m_queueFamilyIndexPerNode.assign(getNodeCount(), queueFamily);

		generateBarriersAndRenderPasses();

	}

	RenderNode* RenderGraphVk::createRenderNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions)
	{
		return new (allocateNodeMemory<RenderNodeVk>()) RenderNodeVk(name, this, numberOfConnectionSlots, slotDefinitions);
	}
	ComputeNode* RenderGraphVk::createComputeNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions)
	{
		return new (allocateNodeMemory<ComputeNodeVk>()) ComputeNodeVk(name, this, numberOfConnectionSlots, slotDefinitions);
	}
	RaytraceNode* RenderGraphVk::createRayTraceNodeInternal(const char* name, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions)
	{
		return new (allocateNodeMemory<RaytraceNodeVk>()) RaytraceNodeVk(name, this, numberOfConnectionSlots, slotDefinitions);
	}

	SwapChainNode* RenderGraphVk::createSwapChainNodeInternal(const char* name)
	{
		RenderGraphNodeSlotDefinition slotDef = { ResourceDimension::TEXTURE_2D,
			native(m_gfxHandle)->getSwapChainFormat(),
			RESOURCE_USAGE_PRESENTABLE_TEXTURE,
			ACCESS_FLAGS_READ,
			SHADERSTAGE_NONE,
			1,
			1
		};

		return new (allocateNodeMemory<SwapChainNodeVk>()) SwapChainNodeVk(name, this, &slotDef, 1);
	}

	void RenderGraphVk::issueBarriers(size_t nodeIndex, VkCommandBuffer buffer)
	{
		BarriersPerNode& barriersPerNode = m_barriers[nodeIndex];

		
		Vector<VkMemoryBarrier>& memBarriersCache = barriersPerNode.memBarriersCache;
		Vector<VkBufferMemoryBarrier>& bufBarriersCache = barriersPerNode.bufBarriersCache;
		Vector<VkImageMemoryBarrier>& imgBarriersCache = barriersPerNode.imgBarriersCache;
		
		memBarriersCache.clear();
		bufBarriersCache.clear();
		imgBarriersCache.clear();

		VkPipelineStageFlags srcStages = 0;
		VkPipelineStageFlags dstStages = 0;

		auto addBarriers = [&memBarriersCache, &bufBarriersCache, &imgBarriersCache](Vector<VkMemoryBarrier>& memoryBarriers, Vector<VkBufferMemoryBarrier>& bufferBarriers, Vector<VkImageMemoryBarrier>& imageBarriers)
		{
			size_t memBarrierOffset = memBarriersCache.size();
			size_t imgBarrierOffset = imgBarriersCache.size();
			size_t bufBarrierOffset = bufBarriersCache.size();

			memBarriersCache.resize(memBarriersCache.size() + memoryBarriers.size());
			bufBarriersCache.resize(bufBarriersCache.size() + bufferBarriers.size());
			imgBarriersCache.resize(imgBarriersCache.size() + imageBarriers.size());

			std::copy(memoryBarriers.data(), memoryBarriers.data() + memoryBarriers.size(), memBarriersCache.data() + memBarrierOffset);
			std::copy(imageBarriers.data(), imageBarriers.data() + imageBarriers.size(), imgBarriersCache.data() + imgBarrierOffset);
			std::copy(bufferBarriers.data(), bufferBarriers.data() + bufferBarriers.size(), bufBarriersCache.data() + bufBarrierOffset);
		};

		for (size_t i = 0; i < barriersPerNode.perSlotDesc.size(); ++i)
		{
			ResourceSlotBarrierDescription& barrierSlotDesc = barriersPerNode.perSlotDesc[i];
			if (!barrierSlotDesc.hasValidBarriers) continue;

			srcStages |= barrierSlotDesc.srcStages;
			dstStages |= barrierSlotDesc.dstStages;
			
			addBarriers(barrierSlotDesc.currentMemoryBarriers, barrierSlotDesc.currentBufferBarriers, barrierSlotDesc.currentImageBarriers);

		}

		bool hasBarrierstoIssue = memBarriersCache.size() > 0 || bufBarriersCache.size() > 0 || imgBarriersCache.size() > 0;

		if (hasBarrierstoIssue)
		{
			vkCmdPipelineBarrier(buffer, srcStages, dstStages, 0, (uint32_t)memBarriersCache.size(), memBarriersCache.data(), (uint32_t)bufBarriersCache.size(), bufBarriersCache.data(), (uint32_t)imgBarriersCache.size(), imgBarriersCache.data());
		}
	}



	void RenderGraphVk::prepareNodeExecution(RenderNodeVk* node, const RenderGraphNodeExecutionContext& context)
	{
		bool needsNewFrameBuffer = false;
		bool hasDepthStencil = node->hasDepthStencil();
		size_t numberOfColorTargets = node->getNumberOfColorTargets();
		size_t frameBufferRenderPassIndex = node->getRenderGraphInternalRenderNodeResourcesIndex();
		size_t totalNumberOfAttachments = numberOfColorTargets + (hasDepthStencil ? 1 : 0);
		VkDevice device = native(m_gfxHandle)->getDevice();

		uint32_t width = 0;
		uint32_t height = 0;

		for (size_t attInd = 0; attInd < totalNumberOfAttachments; ++attInd)
		{
			bool isDepthStencilAttachment = attInd >= numberOfColorTargets;
			size_t slotIndex = isDepthStencilAttachment ? node->getNodeSlotIndexForDepthStencil() : node->getNodeSlotIndexForRenderTargetIndex(attInd);
			const RenderGraphResourceId resId = getRenderGraphResourceIdUsedInSlot(node->getSortedIndex(), slotIndex);
			const RenderGraphResourceDescription& resDesc = getRenderGraphResourceDescription(resId);

			if(isResourceBoundThisFrame(resId))
			{
				needsNewFrameBuffer = true;
			}

			assert(m_boundRenderGraphResources[resId].textureHandles.size() == 1 && "Binding more than one resource per slot is not allowed for rendertargets!");

			TextureHandleVk* texHandle = native(m_boundRenderGraphResources[resId].textureHandles[0]);

			if (attInd == 0)
			{
				width = texHandle->createInfo.extent.width;
				height = texHandle->createInfo.extent.height;

			}
			else
			{
				assert(texHandle->createInfo.extent.width == width && "Renderpass attachment dimensions don't match!");
				assert(texHandle->createInfo.extent.height == height && "Renderpass attachment dimensions don't match!");

			}
		}


		if (needsNewFrameBuffer)
		{
			if (m_frameBuffers[frameBufferRenderPassIndex] != VK_NULL_HANDLE)
			{
				native(m_gfxHandle)->getResourceManager()->deferredDestroyVkResource(m_frameBuffers[frameBufferRenderPassIndex]);
				m_frameBuffers[frameBufferRenderPassIndex] = VK_NULL_HANDLE;
			}

			m_frameBuffers[frameBufferRenderPassIndex] = createFrameBuffer(node);
		}

		VkRenderPassBeginInfo renderPassBeginInfo = {};
		renderPassBeginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
		renderPassBeginInfo.renderPass = m_renderPasses[frameBufferRenderPassIndex];
		renderPassBeginInfo.framebuffer = m_frameBuffers[frameBufferRenderPassIndex];
		renderPassBeginInfo.renderArea = { {0, 0}, {width, height} };
		renderPassBeginInfo.pClearValues = node->getClearValues();
		renderPassBeginInfo.clearValueCount = node->getClearValueCount();

		vkCmdBeginRenderPass(native(context.cmdBuffer), &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);
	}
	void RenderGraphVk::prepareNodeExecution(ComputeNodeVk* node, const RenderGraphNodeExecutionContext& context)
	{
		
	}
	void RenderGraphVk::prepareNodeExecution(RaytraceNodeVk* node, const RenderGraphNodeExecutionContext& context)
	{

	}

	void RenderGraphVk::endNodeExecution(RenderNodeVk* node, const RenderGraphNodeExecutionContext& context)
	{
		vkCmdEndRenderPass(native(context.cmdBuffer));
	}
	void RenderGraphVk::endNodeExecution(ComputeNodeVk* node, const RenderGraphNodeExecutionContext& context)
	{

	}
	void RenderGraphVk::endNodeExecution(RaytraceNodeVk* node, const RenderGraphNodeExecutionContext& context)
	{

	}


	void RenderGraphVk::afterPrepareExecution()
	{
		VkSemaphore waitSemaphore = native(m_gfxHandle)->getResourceManager()->getLastSignaledSemaphore();
		VkSemaphore semaphoreOut;
		m_queueTransitionHelper.issueTransitionBarriers(native(m_gfxHandle)->getSubmissionThread(), 0, &waitSemaphore, 1, semaphoreOut);
		if (semaphoreOut != VK_NULL_HANDLE)
		{
			native(m_gfxHandle)->getResourceManager()->overrideLastSignaledSemaphore(semaphoreOut);
		}
	}
	void RenderGraphVk::beginExecution()
	{
		RenderGraphImpl::beginExecution();
	}
	void RenderGraphVk::endExecution()
	{
		RenderGraphImpl::endExecution();
	}
	void RenderGraphVk::afterRenderGraphSubmit()
	{
		RenderGraphImpl::afterRenderGraphSubmit();
		m_queueTransitionHelper.clearBarriers();
	}


	void RenderGraphVk::executeNodesInternal(RenderGraphNode** nodes, size_t nodeCount, const RenderGraphNodeExecutionContext& context)
	{

		
		for (size_t i = 0; i < nodeCount; ++i)
		{
			size_t nodeIndex = nodes[i]->getSortedIndex();
			GpuTimerId nodeTimer = beginNodeMarker(nodes[i], context.cmdBuffer);
			issueBarriers(nodeIndex, native(context.cmdBuffer));

			switch (nodes[i]->getType())
			{
				case RenderGraphNode::Type::COMPUTE:
					prepareNodeExecution(static_cast<ComputeNodeVk*>(nodes[i]), context);
					break;
				case RenderGraphNode::Type::RENDER:
					prepareNodeExecution(static_cast<RenderNodeVk*>(nodes[i]), context);
					break;
				case RenderGraphNode::Type::RAYTRACE:
					prepareNodeExecution(static_cast<RaytraceNodeVk*>(nodes[i]), context);
					break;
			}


			invokeNodeCallback(nodes[i],context);

			switch (nodes[i]->getType())
			{
			case RenderGraphNode::Type::COMPUTE:
				endNodeExecution(static_cast<ComputeNodeVk*>(nodes[i]), context);
				break;
			case RenderGraphNode::Type::RENDER:
				endNodeExecution(static_cast<RenderNodeVk*>(nodes[i]), context);
				break;
			case RenderGraphNode::Type::RAYTRACE:
				endNodeExecution(static_cast<RaytraceNodeVk*>(nodes[i]), context);
				break;
			}
			endNodeMarker(nodes[i], context.cmdBuffer, nodeTimer);
		}

	}

	GpuTimerId RenderGraphVk::beginNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd)
	{
		const VkExtensions& ext = native(m_gfxHandle)->getVkExtFuncs();
		if (ext.vkCmdBeginDebugUtilsLabelEXT)
		{
			VkDebugUtilsLabelEXT label = {};
			label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
			label.pLabelName = getNodeMarkerName(node);
			ext.vkCmdBeginDebugUtilsLabelEXT(native(cmd), &label);
		}
		return RenderGraphImpl::beginNodeMarker(node, cmd);
	}

	void RenderGraphVk::endNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd, GpuTimerId timer)
	{
		RenderGraphImpl::endNodeMarker(node, cmd, timer);
		const VkExtensions& ext = native(m_gfxHandle)->getVkExtFuncs();
		if (ext.vkCmdEndDebugUtilsLabelEXT)
		{
			ext.vkCmdEndDebugUtilsLabelEXT(native(cmd));
		}
	}

	void RenderGraphVk::fillAttachmentDescription(RenderNode* node, size_t slot, VkImageLayout initialLayout, VkImageLayout finalLayout, VkAttachmentDescription& descOut) const
	{
		size_t nodeIndex = node->getSortedIndex();
		size_t numberOfInputEdges = node->getNumberOfInputEdges(slot);
		size_t numberOfOutputEdges = node->getNumberOfOutputEdges(slot);
		
		const RenderGraphNodeSlotDefinition& slotDef = node->getNodeSlotResourceDefinition(slot);
		RenderGraphResourceId resID = getRenderGraphResourceIdUsedInSlot(nodeIndex, slot);

		const RenderGraphResourceDescription& resDesc = getRenderGraphResourceDescription(resID);
		bool isDepthStencil = node->getNodeSlotIndexForDepthStencil() == slot;
		bool isFirstUsage = numberOfInputEdges == 0;
		bool isLastUsage = numberOfOutputEdges == 0;

		bool forceLoad = (slotDef.flags & RGNS_FLAG_ALWAYS_REQUIRE_LOAD) != 0;
		bool forceStore = (slotDef.flags & RGNS_FLAG_ALWAYS_REQUIRE_STORE) != 0;
		bool hasClear = slotDef.clearFrequency == RenderNodeClearFrequency::ALWAYS;

		descOut.flags = 0;
		descOut.format = yaptFormatToVk(resDesc.resourceFormat);
		descOut.samples = VK_SAMPLE_COUNT_1_BIT; //TODO: support MS

		VkAttachmentLoadOp loadOp = (forceLoad || !isFirstUsage) ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		loadOp = hasClear ? VK_ATTACHMENT_LOAD_OP_CLEAR : loadOp;

		VkAttachmentStoreOp storeOp = (forceStore || !isLastUsage) ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;

		if (isDepthStencil)
		{
			descOut.stencilLoadOp = loadOp;
			descOut.stencilStoreOp = storeOp;
			descOut.loadOp = loadOp;
			descOut.storeOp = storeOp;
		}
		else
		{
			descOut.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			descOut.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
			descOut.loadOp = loadOp;
			descOut.storeOp = storeOp;
		}
		
		descOut.initialLayout = initialLayout;
		descOut.finalLayout = finalLayout;
	}

	VkFramebuffer RenderGraphVk::createFrameBuffer(RenderNodeVk* node) const
	{
		const uint32_t MAX_IMAGE_VIEWS = 16;
		std::array<VkImageView, MAX_IMAGE_VIEWS> imageViews;

		bool needsNewFrameBuffer = false;
		bool hasDepthStencil = node->hasDepthStencil();
		size_t numberOfColorTargets = node->getNumberOfColorTargets();
		size_t totalNumberOfAttachments = numberOfColorTargets + (hasDepthStencil ? 1 : 0);
		size_t frameBufferRenderPassIndex = node->getRenderGraphInternalRenderNodeResourcesIndex();
		VkDevice device = native(m_gfxHandle)->getDevice();

		uint32_t width = 0;
		uint32_t height = 0;
		uint32_t layers = 0;

		for (size_t attInd = 0; attInd < totalNumberOfAttachments; ++attInd)
		{
			bool isDepthStencilAttachment = attInd >= numberOfColorTargets;
			size_t slotIndex = isDepthStencilAttachment ? node->getNodeSlotIndexForDepthStencil() : node->getNodeSlotIndexForRenderTargetIndex(attInd);
			const RenderGraphResourceId resId = getRenderGraphResourceIdUsedInSlot(node->getSortedIndex(), slotIndex);
			const RenderGraphResourceView& view = m_resourceDataPerNodeSlot[node->getSortedIndex()].resourceViewPerSlot[slotIndex];
			const RenderGraphResourceDescription& resDesc = getRenderGraphResourceDescription(resId);

			assert(view.textureViews.size() == 1 && "Binding more than one resource per slot is not allowed for rendertargets!");
			assert(m_boundRenderGraphResources[resId].textureHandles.size() == 1 && "Binding more than one resource per slot is not allowed for rendertargets!");

			TextureHandleVk* texHandle = native(m_boundRenderGraphResources[resId].textureHandles[0]);
			
			if (attInd == 0)
			{
				width = texHandle->createInfo.extent.width;
				height = texHandle->createInfo.extent.height;
				layers = resDesc.arraySliceCount;
			}
			else
			{
				assert(texHandle->createInfo.extent.width == width && "Framebuffer attachment dimensions don't match!");
				assert(texHandle->createInfo.extent.height == height && "Framebuffer attachment dimensions don't match!");
				assert(resDesc.arraySliceCount == layers && "Framebuffer attachment dimensions don't match!");
			}
			
			

			imageViews[attInd] = native(view.textureViews[0]);
		}

		VkFramebufferCreateInfo fbCreateInfo = {};
		fbCreateInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		fbCreateInfo.pNext = nullptr;
		fbCreateInfo.flags = 0;

		fbCreateInfo.renderPass = m_renderPasses[frameBufferRenderPassIndex];
		fbCreateInfo.attachmentCount = (uint32_t)totalNumberOfAttachments;
		fbCreateInfo.pAttachments = imageViews.data();
		fbCreateInfo.width = width;
		fbCreateInfo.height = height;
		fbCreateInfo.layers = layers;

		VkFramebuffer fb;
		checkForVkError(vkCreateFramebuffer(device, &fbCreateInfo, VK_ALLOC_CB, &fb));
		return fb;

	}

	const RenderGraphResourceUsage* RenderGraphVk::findNeighbourUsage(size_t nodeIndex, size_t slotIndex, bool previous) const
	{
		RenderGraphResourceRequirements& requirements = const_cast<RenderGraphResourceRequirements&>(m_resourceRequirements);
		const NodeSlotIdentifier* nodeSlots = nullptr;
		size_t nodeSlotCount = 0;
		requirements.getNodeSlotsUsingResource(getRenderGraphResourceIdUsedInSlot(nodeIndex, slotIndex), nodeSlots, nodeSlotCount);

		const NodeSlotIdentifier* found = nullptr;
		for (size_t i = 0; i < nodeSlotCount; ++i)
		{
			size_t candidate = nodeSlots[i].sortedNodeIndex;
			bool onSide = previous ? candidate < nodeIndex : candidate > nodeIndex;
			bool closer = found == nullptr || (previous ? candidate > found->sortedNodeIndex : candidate < found->sortedNodeIndex);
			if (onSide && closer)
			{
				found = &nodeSlots[i];
			}
		}
		return found != nullptr ? &requirements.getRenderGraphResourceUsage(found->sortedNodeIndex, found->slotIndex) : nullptr;
	}

	void RenderGraphVk::addFollowingReaders(size_t nodeIndex, size_t slotIndex, VkPipelineStageFlags& stages, VkAccessFlags& access) const
	{
		RenderGraphResourceRequirements& requirements = const_cast<RenderGraphResourceRequirements&>(m_resourceRequirements);
		const NodeSlotIdentifier* nodeSlots = nullptr;
		size_t nodeSlotCount = 0;
		requirements.getNodeSlotsUsingResource(getRenderGraphResourceIdUsedInSlot(nodeIndex, slotIndex), nodeSlots, nodeSlotCount);

		auto isReader = [](const RenderGraphResourceDescription& desc)
		{
			return (desc.accessFlags & ACCESS_FLAGS_WRITE) == 0 &&
				(desc.resourceUsage & (RESOURCE_USAGE_RENDER_TARGET_TEXTURE | RESOURCE_USAGE_DEPTH_TEXTURE | RESOURCE_USAGE_STENCIL_TEXTURE)) == 0;
		};

		size_t endNode = getNodeCount();
		for (size_t i = 0; i < nodeSlotCount; ++i)
		{
			const size_t candidate = nodeSlots[i].sortedNodeIndex;
			if (candidate > nodeIndex && !isReader(requirements.getRenderGraphResourceUsage(candidate, nodeSlots[i].slotIndex).resourceDescription))
			{
				endNode = std::min(endNode, candidate);
			}
		}

		for (size_t i = 0; i < nodeSlotCount; ++i)
		{
			const size_t candidate = nodeSlots[i].sortedNodeIndex;
			if (candidate > nodeIndex && candidate < endNode)
			{
				const RenderGraphResourceDescription& desc = requirements.getRenderGraphResourceUsage(candidate, nodeSlots[i].slotIndex).resourceDescription;
				stages |= getPipelineStageFlags(desc.resourceUsage, desc.accessFlags, desc.shaderStages);
				access |= yaptUsageAccessToVkAccess(desc.resourceUsage, desc.accessFlags);
			}
		}
	}

	VkRenderPass RenderGraphVk::createRenderPass(RenderNode* node) const
	{
		VkRenderPass renderPass;
		VkRenderPassCreateInfo createInfo{};
		VkSubpassDescription subPassDesc;
		Vector<VkAttachmentDescription> attachments;
		Vector<VkAttachmentReference> attachmentReferences;

		VkSubpassDependency subPassDependencies[2]; //We don't in reality always need 2 dependencies since if it's for example the first usage for all resources in the pass, we have barrier taking care of dependencies and no need to do it here
		
		
		size_t numberOfColorAttachments = node->getNumberOfColorTargets();
		bool hasDepthStencil = node->hasDepthStencil();
		size_t depthStencilNodeSlot = hasDepthStencil ? node->getNodeSlotIndexForDepthStencil() : -1;
		attachments.resize(numberOfColorAttachments + (hasDepthStencil ? 1 : 0));
		attachmentReferences.resize(attachments.size());
		

		createInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
		createInfo.pNext = VK_NULL_HANDLE;
		createInfo.flags = 0;
		createInfo.subpassCount = 1;
		createInfo.pSubpasses = &subPassDesc;
		createInfo.attachmentCount = (uint32_t)attachments.size();
		createInfo.pAttachments = attachments.data();
		

		size_t nodeIndex = node->getSortedIndex();
		uint32_t toQueueFamilyIndex = m_queueFamilyIndexPerNode[node->getSortedIndex()];

		VkAccessFlags accessBeforeSubpass = 0;
		VkAccessFlags accessAfterSubpass = 0;
		VkAccessFlags accessDuringSubpass = 0;

		VkPipelineStageFlags stagesBeforeSubpass = 0;
		VkPipelineStageFlags stagesDuringSubpass = 0;
		VkPipelineStageFlags stagesAfterSubpass = 0;

		for (size_t attInd = 0; attInd < attachments.size(); ++attInd)
		{
			bool isDepthStencilAttachment = attInd >= numberOfColorAttachments;
			size_t slotIndex = isDepthStencilAttachment ? node->getNodeSlotIndexForDepthStencil() : node->getNodeSlotIndexForRenderTargetIndex(attInd);
			VkAttachmentDescription& attachDesc = attachments[attInd];
			VkAttachmentReference& attachRef = attachmentReferences[attInd];

			//the layouts and dependencies around the pass come from the usages right before and after it in the sorted graph:
			//following the edges misses a reader in between, e.g. a pass sampling this attachment before another pass draws into it
			const RenderGraphResourceUsage* previousUsage = findNeighbourUsage(nodeIndex, slotIndex, true);
			const RenderGraphResourceUsage* nextUsage = findNeighbourUsage(nodeIndex, slotIndex, false);

			VkAccessFlags accessCurrent;
			VkImageLayout currentLayout;

			VkAccessFlags accessBefore;
			VkImageLayout initialLayout;

			VkAccessFlags accessAfter;
			VkImageLayout finalLayout;
			{
				const RenderGraphNodeSlotDefinition& slotDef = node->getNodeSlotResourceDefinition(slotIndex);
				accessCurrent = yaptUsageAccessToVkAccess(slotDef.resourceDescription.resourceUsage, slotDef.resourceDescription.accessFlags);
				currentLayout = yaptUsageToVkImageLayout(slotDef.resourceDescription.resourceUsage, slotDef.resourceDescription.accessFlags);
				stagesDuringSubpass |= getPipelineStageFlags(slotDef.resourceDescription.resourceUsage, slotDef.resourceDescription.accessFlags, slotDef.resourceDescription.shaderStages);
				accessDuringSubpass |= accessCurrent;
			}

			if (previousUsage == nullptr)
			{
				//the frame start barriers bring it here
				accessBefore = accessCurrent;
				initialLayout = currentLayout;
			}
			else
			{
				const RenderGraphResourceDescription& desc = previousUsage->resourceDescription;
				initialLayout = yaptUsageToVkImageLayout(desc.resourceUsage, desc.accessFlags);
				accessBefore = yaptUsageAccessToVkAccess(desc.resourceUsage, desc.accessFlags);
				stagesBeforeSubpass |= getPipelineStageFlags(desc.resourceUsage, desc.accessFlags, desc.shaderStages);
				accessBeforeSubpass |= accessBefore;
			}

			if (nextUsage == nullptr)
			{
				finalLayout = currentLayout;
				accessAfter = accessCurrent;
			}
			else
			{
				const RenderGraphResourceDescription& desc = nextUsage->resourceDescription;
				finalLayout = yaptUsageToVkImageLayout(desc.resourceUsage, desc.accessFlags);
				accessAfter = yaptUsageAccessToVkAccess(desc.resourceUsage, desc.accessFlags);
				stagesAfterSubpass |= getPipelineStageFlags(desc.resourceUsage, desc.accessFlags, desc.shaderStages);
				accessAfterSubpass |= accessAfter;
				//no reader of an attachment has a barrier of its own
				addFollowingReaders(nodeIndex, slotIndex, stagesAfterSubpass, accessAfterSubpass);
			}

			fillAttachmentDescription(node, slotIndex, initialLayout, finalLayout, attachDesc);
			attachRef.attachment = (uint32_t)attInd;
			attachRef.layout = currentLayout;
		}

		//Simple dependencies, one for before and for after subpass
		subPassDependencies[0].dependencyFlags = 0;
		subPassDependencies[0].dstAccessMask = accessDuringSubpass;
		subPassDependencies[0].srcAccessMask = accessBeforeSubpass;
		subPassDependencies[0].dstStageMask = stagesDuringSubpass;
		subPassDependencies[0].srcStageMask = stagesBeforeSubpass;
		subPassDependencies[0].dstSubpass = 0;
		subPassDependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;

		subPassDependencies[1].dependencyFlags = 0;
		subPassDependencies[1].dstAccessMask = accessAfterSubpass;
		subPassDependencies[1].srcAccessMask = accessDuringSubpass;
		subPassDependencies[1].dstStageMask = stagesAfterSubpass;
		subPassDependencies[1].srcStageMask = stagesDuringSubpass;
		subPassDependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
		subPassDependencies[1].srcSubpass = 0;

		//if there are no attachments for a subpass that needs a dependency (either all inputs are first use where a barrier handles the sync, and/or all attachments are last use, where a barrier in the next first use handles the depdendency) 
		uint32_t subPassDepsCount = 2;
		uint32_t subPassDepsOffset = 0;
		if (stagesBeforeSubpass == 0)
		{
			--subPassDepsCount;
			++subPassDepsOffset;
		}
		if (stagesAfterSubpass == 0)
		{
			--subPassDepsCount;
		}

		createInfo.dependencyCount = subPassDepsCount;
		createInfo.pDependencies = &subPassDependencies[subPassDepsOffset];

		subPassDesc.colorAttachmentCount = (uint32_t)numberOfColorAttachments;
		subPassDesc.pColorAttachments = attachmentReferences.data();
		subPassDesc.pDepthStencilAttachment = hasDepthStencil ? &attachmentReferences.back() : VK_NULL_HANDLE;
		//for now we only have one subpass per renderpass and don't support MS so some of the attachments are always 0
		subPassDesc.inputAttachmentCount = 0;
		subPassDesc.pInputAttachments = VK_NULL_HANDLE;
		subPassDesc.preserveAttachmentCount = 0;
		subPassDesc.pPreserveAttachments = VK_NULL_HANDLE;
		subPassDesc.pResolveAttachments = VK_NULL_HANDLE;

		subPassDesc.flags = 0;
		subPassDesc.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;


		VkResult res = vkCreateRenderPass(native(getGfxApiHandle())->getDevice(), &createInfo, VK_ALLOC_CB, &renderPass);
		assert(res == VK_SUCCESS);
		return renderPass;
	}


	void RenderGraphVk::calcUsedSubresourceIndices(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& usage, size_t* indicesOut)
	{
		uint32_t subResourcesCount = usage.resourceDescription.arraySliceCount * usage.resourceDescription.mipCount;
		for (uint32_t i = 0; i < subResourcesCount; ++i)
		{
			uint32_t arraySlice = usage.arraySliceOffset + i / usage.resourceDescription.mipCount;
			uint32_t mipSlice = usage.mipOffset + i % usage.resourceDescription.mipCount;


			uint32_t subResourceIndex = calculateSubresourceIndex(mipSlice, arraySlice, resourceDesc.mipCount, resourceDesc.arraySliceCount);
			indicesOut[i] = (size_t)subResourceIndex;
		}
	}

	void RenderGraphVk::generateBarriersAndRenderPasses()
	{
		const size_t nodeCount = getNodeCount();
		m_barriers.resize(nodeCount);

		releaseRenderPassesAndFrameBuffers();

		for (size_t nodeIndex = 0; nodeIndex != nodeCount; ++nodeIndex)
		{
			if (m_nodes[nodeIndex]->getType() == RenderGraphNode::Type::RENDER)
			{
				RenderNodeVk* rNode = static_cast<RenderNodeVk*>(m_nodes[nodeIndex]);
				VkRenderPass rp = createRenderPass(rNode);
				size_t rpIndex = m_renderPasses.size();
				m_renderPasses.push_back(rp);
				rNode->setRenderGraphResourcesIndex((uint32_t)rpIndex);
				rNode->setRenderPass(rp, 0);
			}

		}

		//framebuffer per renderpass
		m_frameBuffers.resize(m_renderPasses.size(), VK_NULL_HANDLE);

		Vector<VkImageLayout>& imageLayouts = m_scratchImageLayouts;

		for (size_t nodeIndex = 0; nodeIndex != nodeCount; ++nodeIndex)
		{
			BarriersPerNode& perNodeBarriers = m_barriers[nodeIndex];
			perNodeBarriers.perSlotDesc.resize(getNodes()[nodeIndex]->getNumberOfSlots());
			for (ResourceSlotBarrierDescription& slotDesc : perNodeBarriers.perSlotDesc)
			{
				slotDesc.srcStages = 0;
				slotDesc.dstStages = 0;
				slotDesc.preGeneratedMemoryBarriers.clear();
				slotDesc.preGeneratedBufferBarriers.clear();
				slotDesc.preGeneratedImageBarriers.clear();
				slotDesc.currentMemoryBarriers.clear();
				slotDesc.currentBufferBarriers.clear();
				slotDesc.currentImageBarriers.clear();
				slotDesc.hasUavBarrier = false;
				slotDesc.isFirstUsageForResource = false;
				slotDesc.hasValidBarriers = false;
			}
		}

		m_perResourceBarrierInfo.resize(m_resourceRequirements.getNumberOfRenderGraphResourceDescriptions());

		for (size_t resourceIndex = 0; resourceIndex < m_resourceRequirements.getNumberOfRenderGraphResourceDescriptions(); ++resourceIndex)
		{
			const RenderGraphResourceDescription& resourceDesc = m_resourceRequirements.getRenderGraphResourceDescription(resourceIndex);

			imageLayouts.assign(size_t(resourceDesc.mipCount * resourceDesc.arraySliceCount), VK_IMAGE_LAYOUT_UNDEFINED);
			auto setImageLayouts = [&imageLayouts, &resourceDesc](const RenderGraphResourceUsage& usage, VkImageLayout layout)
			{
				for (uint32_t arraySlice = 0; arraySlice < usage.resourceDescription.arraySliceCount; ++arraySlice)
				{
					for (uint32_t mipIndex = 0; mipIndex < usage.resourceDescription.mipCount; ++mipIndex)
					{
						imageLayouts[calculateSubresourceIndex(mipIndex + usage.mipOffset, arraySlice + usage.arraySliceOffset, resourceDesc.mipCount, resourceDesc.arraySliceCount)] = layout;
					}
				}
			};

			const NodeSlotIdentifier* nodeSlotIdentifiers;
			size_t numberOfNodeSlotIdentifiers;
			m_resourceRequirements.getNodeSlotsUsingResource(resourceIndex, nodeSlotIdentifiers, numberOfNodeSlotIdentifiers);

			for (size_t resourceUsageIndex = 0; resourceUsageIndex < numberOfNodeSlotIdentifiers; ++resourceUsageIndex)
			{
				size_t nodeIndex = nodeSlotIdentifiers[resourceUsageIndex].sortedNodeIndex;
				size_t slotIndex = nodeSlotIdentifiers[resourceUsageIndex].slotIndex;

				BarriersPerNode& perNodeBarriers = m_barriers[nodeIndex];
				RenderGraphNode* node = getNodes()[nodeIndex];

				uint32_t toQueueFamilyIndex = m_queueFamilyIndexPerNode[node->getSortedIndex()];


				ResourceSlotBarrierDescription& perSlotBarriers = perNodeBarriers.perSlotDesc[slotIndex];
				const RenderGraphResourceUsage& usageInThisSlot = m_resourceRequirements.getRenderGraphResourceUsage(nodeIndex, slotIndex);

				perSlotBarriers.srcStages = 0;
				perSlotBarriers.dstStages = getPipelineStageFlags(usageInThisSlot.resourceDescription.resourceUsage, usageInThisSlot.resourceDescription.accessFlags, usageInThisSlot.resourceDescription.shaderStages);
				perSlotBarriers.hasValidBarriers = true;

				size_t numberOfInputEdges = node->getNumberOfInputEdges(slotIndex);

				bool isFirstUsage = numberOfInputEdges == 0;
				perSlotBarriers.isFirstUsageForResource = isFirstUsage;

				VkImageMemoryBarrier imgBarrier;
				VkBufferMemoryBarrier bufferBarrier;
				VkMemoryBarrier memoryBarrier;

				if (isFirstUsage)
				{
					size_t lastUsedNode = nodeSlotIdentifiers[numberOfNodeSlotIdentifiers - 1].sortedNodeIndex;
					size_t lastUsedSlot = nodeSlotIdentifiers[numberOfNodeSlotIdentifiers - 1].slotIndex;

					const RenderGraphResourceUsage& lastUsage = m_resourceRequirements.getRenderGraphResourceUsage(lastUsedNode, lastUsedSlot);
					uint32_t fromQueueFamilyIndex = m_queueFamilyIndexPerNode[lastUsedNode];
						GeneralPerResourceTransitionInformation& resourceTransitionInfo = m_perResourceBarrierInfo[resourceIndex];
					AccessFlagsAndLayout lastState;
					lastState.access = yaptUsageAccessToVkAccess(lastUsage.resourceDescription.resourceUsage, lastUsage.resourceDescription.accessFlags);
					lastState.layout = yaptUsageToVkImageLayout(lastUsage.resourceDescription.resourceUsage, lastUsage.resourceDescription.accessFlags);
					resourceTransitionInfo.lastStateInGraph = lastState;
				}
				else
				{

					//TODO: There is a hazard that if the rendertarget is not a single subresource, and different subresources have different layout (several inputs of different layouts), we should be creating barriers to take care of this. for now we assert
					assert((usageInThisSlot.resourceDescription.resourceUsage & (RESOURCE_USAGE_RENDER_TARGET_TEXTURE | RESOURCE_USAGE_DEPTH_TEXTURE | RESOURCE_USAGE_STENCIL_TEXTURE)) == 0 || numberOfInputEdges < 2);

					for (size_t inputIndex = 0; inputIndex != numberOfInputEdges; ++inputIndex)
					{
						const RenderGraphNodeEdge* edge = node->getInputEdge(slotIndex, inputIndex);
						const RenderGraphResourceUsage& previousUsage = m_resourceRequirements.getRenderGraphResourceUsage(edge->fromNode->getSortedIndex(), edge->fromSlot);

						uint32_t fromQueueFamilyIndex = m_queueFamilyIndexPerNode[edge->fromNode->getSortedIndex()];
						//if used in renderpass (or previous usage was renderpass), have renderpass define the dependencies. first usage is an exception since we don't want to create another renderpass if the previous state passed in is different than when RP was created. 
						if (((usageInThisSlot.resourceDescription.resourceUsage | previousUsage.resourceDescription.resourceUsage) & (RESOURCE_USAGE_RENDER_TARGET_TEXTURE | RESOURCE_USAGE_DEPTH_TEXTURE | RESOURCE_USAGE_STENCIL_TEXTURE)) != 0)
						{
							perSlotBarriers.hasValidBarriers = false;
							continue;
						}

						GeneratedBarrierTypeMask generatedBarriersMask = createBarrierIfRequired(usageInThisSlot.resourceDescription.resourceDimensions, usageInThisSlot.resourceDescription.resourceFormat,
							previousUsage.resourceDescription.resourceUsage, previousUsage.resourceDescription.accessFlags, usageInThisSlot.resourceDescription.resourceUsage, usageInThisSlot.resourceDescription.accessFlags,
							previousUsage.arraySliceOffset, previousUsage.mipOffset, previousUsage.resourceDescription.arraySliceCount, previousUsage.resourceDescription.mipCount, fromQueueFamilyIndex, toQueueFamilyIndex,
							imgBarrier, bufferBarrier, memoryBarrier);

						if (generatedBarriersMask & GENERATED_BARRIER_TYPE_IMAGE)
						{
							//because different nodes can use same resource as readonly without having dependency, need to track the actual layout (we might have already transitioned to the correct layout in some previous node which also used this resource as readonly)
							VkImageLayout previousLayout = VK_IMAGE_LAYOUT_UNDEFINED;
							for (uint32_t arraySlice = 0; arraySlice < previousUsage.resourceDescription.arraySliceCount; ++arraySlice)
							{
								for (uint32_t mipIndex = 0; mipIndex < previousUsage.resourceDescription.mipCount; ++mipIndex)
								{
									uint32_t subResourceIndex = calculateSubresourceIndex(mipIndex + previousUsage.mipOffset, arraySlice + previousUsage.arraySliceOffset, resourceDesc.mipCount, resourceDesc.arraySliceCount);
									if (previousLayout == VK_IMAGE_LAYOUT_UNDEFINED)
									{
										previousLayout = imageLayouts[subResourceIndex];
									}
									else
									{
										assert(previousLayout == imageLayouts[subResourceIndex]); //all the subresources from previous stage should be in the same layout
									}
									imageLayouts[subResourceIndex] = imgBarrier.newLayout;
								}
							}
							assert(previousLayout != VK_IMAGE_LAYOUT_UNDEFINED && "The transition would discard the contents");
							imgBarrier.oldLayout = previousLayout;
							perSlotBarriers.preGeneratedImageBarriers.push_back(imgBarrier);
						}

						if (generatedBarriersMask & GENERATED_BARRIER_TYPE_BUFFER)
						{
							perSlotBarriers.preGeneratedBufferBarriers.push_back(bufferBarrier);
						}

						if (generatedBarriersMask & GENERATED_BARRIER_TYPE_MEMORY)
						{
							perSlotBarriers.preGeneratedMemoryBarriers.push_back(memoryBarrier);
						}

						//TODO: if the previous usage and current usage are from different queue families, need both release and acquire barriers. Ignored for now.
						assert(fromQueueFamilyIndex == toQueueFamilyIndex);

						perSlotBarriers.srcStages |= getPipelineStageFlags(previousUsage.resourceDescription.resourceUsage, previousUsage.resourceDescription.accessFlags, previousUsage.resourceDescription.shaderStages);

					}
				}

				//transitions without a barrier from above: the frame start barriers for the first usage, and the render pass, which ends in the layout of the next usage
				const bool isAttachment = (usageInThisSlot.resourceDescription.resourceUsage & (RESOURCE_USAGE_RENDER_TARGET_TEXTURE | RESOURCE_USAGE_DEPTH_TEXTURE | RESOURCE_USAGE_STENCIL_TEXTURE)) != 0;
				if (resourceDesc.resourceDimensions != ResourceDimension::BUFFER && (isFirstUsage || isAttachment))
				{
					const RenderGraphResourceUsage* nextUsage = isAttachment ? findNeighbourUsage(nodeIndex, slotIndex, false) : nullptr;
					const RenderGraphResourceDescription& desc = nextUsage != nullptr ? nextUsage->resourceDescription : usageInThisSlot.resourceDescription;
					setImageLayouts(usageInThisSlot, yaptUsageToVkImageLayout(desc.resourceUsage, desc.accessFlags));
				}
			}
		}
	}


	static bool needsAccessBarrier(VkAccessFlags previous, VkAccessFlags current)
	{
		const VkAccessFlags writeAccess = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
			| VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		//read after read needs nothing, anything involving a write does
		return previous != 0 && ((previous | current) & writeAccess) != 0;
	}

	bool RenderGraphVk::isUsingFullResource(const RenderGraphResourceDescription& resourceDesc,  const RenderGraphResourceUsage& to)
	{
		 
		bool isFullResource = to.mipOffset == 0 
		&& to.arraySliceOffset == 0
		&& resourceDesc.arraySliceCount == to.resourceDescription.arraySliceCount
		&& resourceDesc.mipCount == to.resourceDescription.mipCount;
		

		return isFullResource;
	}

	void RenderGraphVk::updateFirstGraphUsageBarriers(RenderGraphResourceId id, size_t numberOfResourcesBound)
	{
		const NodeSlotIdentifier* nodeSlotIdentifiers;
		size_t numberOfNodeSlotIdentifiers;
		m_resourceRequirements.getNodeSlotsUsingResource(id, nodeSlotIdentifiers, numberOfNodeSlotIdentifiers);

		GeneralPerResourceTransitionInformation& resourceTransitionInfo = m_perResourceBarrierInfo[id];
		for (size_t i = 0; i < numberOfNodeSlotIdentifiers; ++i)
		{
			size_t nodeIndex = nodeSlotIdentifiers[i].sortedNodeIndex;
			size_t slotIndex = nodeSlotIdentifiers[i].slotIndex;
			ResourceSlotBarrierDescription& barrierDescs = m_barriers[nodeIndex].perSlotDesc[slotIndex];
			uint32_t toQueueFamilyIndex = m_queueFamilyIndexPerNode[nodeIndex];

			//if this is the first usage for a resource, need to copy the above barriers to be executed on the first time running the graph + barriers to transition to whatever "state" is needed.
			if (barrierDescs.isFirstUsageForResource)
			{
				barrierDescs.currentBufferBarriers.clear();
				barrierDescs.currentImageBarriers.clear();
				barrierDescs.currentMemoryBarriers.clear();

				barrierDescs.srcStages = VK_PIPELINE_STAGE_NONE;
				//barriers to transition to graph
				for (size_t resIndex = 0; resIndex < numberOfResourcesBound; ++resIndex)
				{

					if (m_boundRenderGraphResources[id].type == BoundResourceType::TEXTURE)
					{
						bool subresourcesShareState = native(m_boundRenderGraphResources[id].textureHandles[resIndex])->currentLayouts.allSubResourcesShareState();
						const RenderGraphResourceUsage& resourceUsage = m_resourceRequirements.getRenderGraphResourceUsage(nodeIndex, slotIndex);
						TextureHandleVk* imageHandle = native(m_boundRenderGraphResources[id].textureHandles[resIndex]);

						uint32_t mipOffset = 0;
						uint32_t mipCount = 1;
						uint32_t arraySliceOffset = 0;
						uint32_t arraySliceCount = 1;

						if (!subresourcesShareState)
						{
							arraySliceOffset = resourceUsage.arraySliceOffset;
							mipOffset = resourceUsage.mipOffset;
						}

						for (uint32_t arraySlice = arraySliceOffset; arraySlice < arraySliceOffset + arraySliceCount; ++arraySlice)
						{
							for (uint32_t mip = mipOffset; mip < mipOffset + mipCount; ++mip)
							{
								VkImageMemoryBarrier imgBarrier;
								uint32_t fromQueueFamilyIndex = imageHandle->owningQueueFamily;
								TextureHandleVk* imageHandle = native(m_boundRenderGraphResources[id].textureHandles[resIndex]);
								VkImageLayout previousLayout = imageHandle->currentLayouts.getStateForSubResource((size_t)calculateSubresourceIndex(mip, arraySlice, resourceUsage.resourceDescription.mipCount, resourceUsage.resourceDescription.arraySliceCount));
								VkImageLayout currentLayout = yaptUsageToVkImageLayout(resourceUsage.resourceDescription.resourceUsage, resourceUsage.resourceDescription.accessFlags);
								VkPipelineStageFlags fromStages = imageHandle->lastUsedStages;
								if (fromStages == VK_PIPELINE_STAGE_NONE)
								{
									fromStages = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
								}
								barrierDescs.srcStages |= fromStages;
								VkAccessFlags currentAccess = yaptUsageAccessToVkAccess(resourceUsage.resourceDescription.resourceUsage, resourceUsage.resourceDescription.accessFlags);
								bool accessHazard = needsAccessBarrier(imageHandle->lastAccess, currentAccess);
								//TODO: correct queue transitions
								if (previousLayout != currentLayout || fromQueueFamilyIndex != toQueueFamilyIndex || accessHazard)
								{
									imgBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
									imgBarrier.pNext = NULL;
									imgBarrier.srcQueueFamilyIndex = fromQueueFamilyIndex;
									imgBarrier.dstQueueFamilyIndex = toQueueFamilyIndex;

									imgBarrier.oldLayout = previousLayout;
									imgBarrier.newLayout = currentLayout;
									//the previous user may be another graph in the same submit, its writes have to be available before the transition
									imgBarrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
									imgBarrier.dstAccessMask = yaptUsageAccessToVkAccess(resourceUsage.resourceDescription.resourceUsage, resourceUsage.resourceDescription.accessFlags);

									imgBarrier.subresourceRange.aspectMask = yaptFormatToAspectFlags(resourceUsage.resourceDescription.resourceFormat);
									imgBarrier.subresourceRange.baseArrayLayer = arraySlice;
									imgBarrier.subresourceRange.baseMipLevel = mip;
									imgBarrier.subresourceRange.layerCount = subresourcesShareState ? resourceUsage.resourceDescription.arraySliceCount : 1;
									imgBarrier.subresourceRange.levelCount = subresourcesShareState ? resourceUsage.resourceDescription.mipCount : 1;
									imgBarrier.image = imageHandle->image;
									barrierDescs.currentImageBarriers.push_back(imgBarrier);
									
									m_queueTransitionHelper.addFromBarriers(&imgBarrier, 1, true);
								}

							}
						}
					}
					else if (m_boundRenderGraphResources[id].type == BoundResourceType::BUFFER)
					{

						const RenderGraphResourceUsage& resourceUsage = m_resourceRequirements.getRenderGraphResourceUsage(nodeIndex, slotIndex);
						BufferHandleVk* bufferHandle = native(m_boundRenderGraphResources[id].bufferHandles[resIndex]);

						VkAccessFlags currentAccess = yaptUsageAccessToVkAccess(resourceUsage.resourceDescription.resourceUsage, resourceUsage.resourceDescription.accessFlags);
						bool queueTransfer = bufferHandle->owningQueueFamily != toQueueFamilyIndex;
						if (queueTransfer || needsAccessBarrier(bufferHandle->lastAccess, currentAccess))
						{
							VkBufferMemoryBarrier barrier{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr };
							//queue transfers are ordered by the transition semaphores, a same queue hazard needs the accesses
							barrier.srcAccessMask = queueTransfer ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
							barrier.dstAccessMask = queueTransfer ? 0 : currentAccess;
							barrier.dstQueueFamilyIndex = toQueueFamilyIndex;
							barrier.srcQueueFamilyIndex = bufferHandle->owningQueueFamily;
							barrier.buffer = bufferHandle->buffer;
							barrier.offset = 0;
							barrier.size = VK_WHOLE_SIZE;

							VkPipelineStageFlags fromStages = bufferHandle->lastUsedStages;
							if (fromStages == VK_PIPELINE_STAGE_NONE)
							{
								fromStages = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
							}
							barrierDescs.srcStages |= fromStages;

							barrierDescs.currentBufferBarriers.push_back(barrier);
							m_queueTransitionHelper.addFromBarriers(&barrier, 1, true);
						}

					}
					else
					{
						assert(!"unknown binding");
					}
				}
			}
		}
	}

	void RenderGraphVk::updateBarriersForResources(RenderGraphResourceId id, size_t numberOfResourcesBound)
	{
		const NodeSlotIdentifier* nodeSlotIdentifiers;
		size_t numberOfNodeSlotIdentifiers;
		m_resourceRequirements.getNodeSlotsUsingResource(id, nodeSlotIdentifiers, numberOfNodeSlotIdentifiers);

		GeneralPerResourceTransitionInformation& resourceTransitionInfo = m_perResourceBarrierInfo[id];

		for (size_t i = 0; i < numberOfNodeSlotIdentifiers; ++i)
		{
			size_t nodeIndex = nodeSlotIdentifiers[i].sortedNodeIndex;
			size_t slotIndex = nodeSlotIdentifiers[i].slotIndex;
			ResourceSlotBarrierDescription& barrierDescs = m_barriers[nodeIndex].perSlotDesc[slotIndex];
			uint32_t toQueueFamilyIndex = m_queueFamilyIndexPerNode[nodeIndex];

			if (barrierDescs.isFirstUsageForResource)
			{
				continue;
			}

			//copy per resource barriers to current barriers (the amount of barriers could potentially change because of more/less resources bound to slot)

			size_t preGeneratedMemoryBarrierCount = barrierDescs.preGeneratedMemoryBarriers.size();
			size_t preGeneratedImageBarrierCount = barrierDescs.preGeneratedImageBarriers.size();
			size_t preGeneratedBufferBarrierCount = barrierDescs.preGeneratedBufferBarriers.size();

			barrierDescs.currentMemoryBarriers.resize(preGeneratedMemoryBarrierCount * numberOfResourcesBound);
			barrierDescs.currentImageBarriers.resize(preGeneratedImageBarrierCount * numberOfResourcesBound);
			barrierDescs.currentBufferBarriers.resize(preGeneratedBufferBarrierCount * numberOfResourcesBound);

			for (size_t resIndex = 0; resIndex < numberOfResourcesBound; ++resIndex)
			{

				if (m_boundRenderGraphResources[id].type == BoundResourceType::TEXTURE)
				{
					size_t imageBarriersPerResource = barrierDescs.preGeneratedImageBarriers.size();
					VkImage imageHandle = native(m_boundRenderGraphResources[id].textureHandles[resIndex])->image;
					for (size_t barrierIndex = 0; barrierIndex < imageBarriersPerResource; ++barrierIndex)
					{
						size_t dstBarrierIndex = resIndex * imageBarriersPerResource + barrierIndex;
						barrierDescs.currentImageBarriers[dstBarrierIndex] = barrierDescs.preGeneratedImageBarriers[barrierIndex];
						barrierDescs.currentImageBarriers[dstBarrierIndex].image = imageHandle;
					}
				}
				else if (m_boundRenderGraphResources[id].type == BoundResourceType::BUFFER)
				{
					size_t bufferBarriersPerResource = barrierDescs.preGeneratedBufferBarriers.size();
					VkBuffer buffer = native(m_boundRenderGraphResources[id].bufferHandles[resIndex])->buffer;
					for (size_t barrierIndex = 0; barrierIndex < bufferBarriersPerResource; ++barrierIndex)
					{
						size_t dstBarrierIndex = resIndex * bufferBarriersPerResource + barrierIndex;
						barrierDescs.currentBufferBarriers[dstBarrierIndex] = barrierDescs.preGeneratedBufferBarriers[barrierIndex];
						barrierDescs.currentBufferBarriers[dstBarrierIndex].buffer = buffer;
					}
				}
				else
				{
					assert(!"unknown binding");
				}

				size_t memoryBarriersPerResource = barrierDescs.preGeneratedMemoryBarriers.size();
				for (size_t barrierIndex = 0; barrierIndex < memoryBarriersPerResource; ++barrierIndex)
				{
					size_t dstBarrierIndex = resIndex * memoryBarriersPerResource + barrierIndex;
					barrierDescs.currentMemoryBarriers[dstBarrierIndex] = barrierDescs.preGeneratedMemoryBarriers[barrierIndex];
				}

			}
		}
	}

	void RenderGraphVk::resolveResourcesBoundInternal(RenderGraphResourceId id)
	{
		size_t boundResourcesCount = getNumberOfBoundResources(id);
		updateFirstGraphUsageBarriers(id, boundResourcesCount);
		updateBarriersForResources(id, boundResourcesCount);
	}
	void RenderGraphVk::resolveResourcesEnteringGraphInternal(RenderGraphResourceId id)
	{
		size_t boundResourcesCount = getNumberOfBoundResources(id);
		updateFirstGraphUsageBarriers(id, boundResourcesCount);
	}
	void RenderGraphVk::setResourcesStateAfterGraphInternal(RenderGraphResourceId id)
	{
		BoundResourceType type = m_boundRenderGraphResources[id].type;

		const NodeSlotIdentifier* nodeSlotIdentifiers;
		size_t numberOfNodeSlotIdentifiers;
		m_resourceRequirements.getNodeSlotsUsingResource(id, nodeSlotIdentifiers, numberOfNodeSlotIdentifiers);

		size_t lastNodeIndex = nodeSlotIdentifiers[numberOfNodeSlotIdentifiers - 1].sortedNodeIndex;
		size_t lastSlotIndex = nodeSlotIdentifiers[numberOfNodeSlotIdentifiers - 1].slotIndex;
		RenderGraphNode* node = getNodes()[lastNodeIndex];
		const RenderGraphNodeSlotDefinition& slotDef = node->getNodeSlotResourceDefinition(lastSlotIndex);

		uint32_t toQueueFamilyIndex = m_queueFamilyIndexPerNode[lastNodeIndex];
		VkShaderStageFlags stageFlags = getPipelineStageFlags(slotDef.resourceDescription.resourceUsage, slotDef.resourceDescription.accessFlags, slotDef.resourceDescription.shaderStages);
		VkAccessFlags lastAccess = yaptUsageAccessToVkAccess(slotDef.resourceDescription.resourceUsage, slotDef.resourceDescription.accessFlags);
		if(type == BoundResourceType::TEXTURE)
		{
			for (size_t i = 0; i < m_boundRenderGraphResources[id].textureHandles.size(); ++i)
			{
				TextureHandleVk* handle = native(m_boundRenderGraphResources[id].textureHandles[i]);
				ResourceStateTracker<VkImageLayout>& tracker = handle->currentLayouts;
				const ResourceStateDescription& desc = getLastStateForResource(id);
				VkImageLayout layout = yaptUsageToVkImageLayout(desc.resourceUsage, desc.accessFlags);
				tracker.setSharedState(layout);
				handle->owningQueueFamily = toQueueFamilyIndex;
				handle->lastUsedStages = stageFlags;
				handle->lastAccess = lastAccess;
			}
		}
		else if (type == BoundResourceType::BUFFER)
		{
			for (size_t i = 0; i < m_boundRenderGraphResources[id].bufferHandles.size(); ++i)
			{
				BufferHandleVk* handle = native(m_boundRenderGraphResources[id].bufferHandles[i]);
				handle->owningQueueFamily = toQueueFamilyIndex;
				handle->lastUsedStages = stageFlags;
				handle->lastAccess = lastAccess;
			}
		}

	}

	VkPipelineStageFlags RenderGraphVk::getPipelineStageFlags(ResourceUsage resourceUsage, AccessFlags accessFlags, ShaderStages shaderStages)
	{
		VkPipelineStageFlags flags = 0;
		FLAGS_CONVERT(resourceUsage, flags, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_COPY_SOURCE, VK_PIPELINE_STAGE_TRANSFER_BIT);
		FLAGS_CONVERT(resourceUsage, flags, RESOURCE_USAGE_VERTEX_BUFFER | RESOURCE_USAGE_INDEX_BUFFER, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT);
		FLAGS_CONVERT(resourceUsage, flags, RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT);
		FLAGS_CONVERT(resourceUsage, flags, RESOURCE_USAGE_RENDER_TARGET_TEXTURE, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
		FLAGS_CONVERT(resourceUsage, flags, RESOURCE_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);

		if ((resourceUsage & RESOURCE_USAGE_DEPTH_STENCIL_TEXTURE) != 0)
		{
			if (accessFlags & ACCESS_FLAGS_WRITE)
			{
				flags |= VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
			}

			if (accessFlags & ACCESS_FLAGS_READ)
			{
				flags |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
			}
		}
		// shader resources
		if ((resourceUsage & (RESOURCE_USAGE_UNIFORM_BUFFER | 
			RESOURCE_USAGE_UNIFORM_TEXEL_BUFFER |
			RESOURCE_USAGE_STORAGE_BUFFER | 
			RESOURCE_USAGE_STORAGE_TEXEL_BUFFER | 
			RESOURCE_USAGE_SAMPLED_TEXTURE | 
			RESOURCE_USAGE_STORAGE_TEXTURE |
			RESOURCE_USAGE_ACCELERATION_STRUCTURE_BUFFER |
			RESOURCE_USAGE_SHADERTABLE_BUFFER)) != 0)
		{
			FLAGS_CONVERT(shaderStages, flags, SHADERSTAGE_VERTEX, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT);
			FLAGS_CONVERT(shaderStages, flags, SHADERSTAGE_HULL, VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT);
			FLAGS_CONVERT(shaderStages, flags, SHADERSTAGE_DOMAIN, VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT);
			FLAGS_CONVERT(shaderStages, flags, SHADERSTAGE_GEOMETRY, VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT);
			FLAGS_CONVERT(shaderStages, flags, SHADERSTAGE_FRAGMENT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
			FLAGS_CONVERT(shaderStages, flags, SHADERSTAGE_COMPUTE, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

			FLAGS_CONVERT(shaderStages, flags, SHADERSTAGE_RT_RAYGENERATION | SHADERSTAGE_RT_MISS | SHADERSTAGE_RT_ANY_HIT | SHADERSTAGE_RT_CLOSEST_HIT | SHADERSTAGE_RT_INTERSECTION, VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR);
		}

		return flags;
	}

	bool RenderGraphVk::getVkAccessMaskTransition(ResourceUsage usageFrom, AccessFlags accessFlagsFrom, ResourceUsage usageTo, AccessFlags accessFlagsTo, VkAccessFlags& from, VkAccessFlags& to)
	{
		if (usageFrom == usageTo && accessFlagsFrom == accessFlagsTo) return false;
		from = yaptUsageAccessToVkAccess(usageFrom, accessFlagsFrom);
		to = yaptUsageAccessToVkAccess(usageTo, accessFlagsTo);

		return true;

	}
	bool RenderGraphVk::getVkImageLayoutTransition(ResourceUsage usageFrom, AccessFlags accessFlagsFrom, ResourceUsage usageTo, AccessFlags accessFlagsTo, VkImageLayout& from, VkImageLayout& to)
	{
		if (usageFrom == usageTo && accessFlagsFrom == accessFlagsTo) return false;
		from = yaptUsageToVkImageLayout(usageFrom, accessFlagsFrom);
		to = yaptUsageToVkImageLayout(usageTo, accessFlagsTo);
		return true;
	}

	RenderGraphVk::GeneratedBarrierTypeMask RenderGraphVk::createBarrierIfRequired(ResourceDimension resDimension, ResourceFormat format, ResourceUsage usageFrom, AccessFlags accessFlagsFrom, ResourceUsage usageTo, AccessFlags accessFlagsTo,
		uint32_t arrayOffset, uint32_t mipOffset, uint32_t arrayCount, uint32_t mipCount, uint32_t srcQueueFamilyIndex, uint32_t dstQueueFamilyIndex,
		VkImageMemoryBarrier& imageBarrierOut, VkBufferMemoryBarrier& bufferBarrierOut, VkMemoryBarrier& memoryBarrier)
	{
		VkAccessFlags fromAccess;
		VkAccessFlags toAccess;
		RenderGraphVk::GeneratedBarrierTypeMask mask = GENERATED_BARRIER_TYPE_NONE;

		bool needsStorageHazardBarrier = false;
		if ((usageTo & (RESOURCE_USAGE_STORAGE_BUFFER | RESOURCE_USAGE_STORAGE_TEXEL_BUFFER | RESOURCE_USAGE_STORAGE_TEXTURE)) != 0 && ((accessFlagsFrom | accessFlagsTo) & ACCESS_FLAGS_WRITE) != 0)
		{
			needsStorageHazardBarrier = true;
		}
		

		if (getVkAccessMaskTransition(usageFrom, accessFlagsFrom, usageTo, accessFlagsTo, fromAccess, toAccess))
		{
			switch (resDimension)
			{
			case ResourceDimension::BUFFER:
			{
				bufferBarrierOut.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
				bufferBarrierOut.pNext = NULL;
				bufferBarrierOut.srcQueueFamilyIndex = srcQueueFamilyIndex;
				bufferBarrierOut.dstQueueFamilyIndex = dstQueueFamilyIndex;

				bufferBarrierOut.srcAccessMask = fromAccess;
				bufferBarrierOut.dstAccessMask = toAccess;

				bufferBarrierOut.offset = 0;
				bufferBarrierOut.size = VK_WHOLE_SIZE;
				bufferBarrierOut.buffer = VK_NULL_HANDLE;

				mask |= GENERATED_BARRIER_TYPE_BUFFER;
			}

			break;
			case ResourceDimension::TEXTURE_1D:
			case ResourceDimension::TEXTURE_1D_ARRAY:
			case ResourceDimension::TEXTURE_2D:
			case ResourceDimension::TEXTURE_2D_ARRAY:
			case ResourceDimension::TEXTURE_3D:
			case ResourceDimension::TEXTURE_CUBEMAP:
			case ResourceDimension::TEXTURE_CUBEMAP_ARRAY:
			{
				VkImageLayout layoutFrom;
				VkImageLayout layoutTo;
				getVkImageLayoutTransition(usageFrom, accessFlagsFrom, usageTo, accessFlagsTo, layoutFrom, layoutTo);

				imageBarrierOut.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
				imageBarrierOut.pNext = NULL;
				imageBarrierOut.srcQueueFamilyIndex = srcQueueFamilyIndex;
				imageBarrierOut.dstQueueFamilyIndex = dstQueueFamilyIndex;

				imageBarrierOut.oldLayout = layoutFrom;
				imageBarrierOut.newLayout = layoutTo;
				imageBarrierOut.srcAccessMask = fromAccess;
				imageBarrierOut.dstAccessMask = toAccess;

				imageBarrierOut.subresourceRange.aspectMask = yaptFormatToAspectFlags(format);
				imageBarrierOut.subresourceRange.baseArrayLayer = arrayOffset;
				imageBarrierOut.subresourceRange.baseMipLevel = mipOffset;
				imageBarrierOut.subresourceRange.layerCount = arrayCount;
				imageBarrierOut.subresourceRange.levelCount = mipCount;

				mask |= GENERATED_BARRIER_TYPE_IMAGE;
			}

			break;

			default:
				assert(!"not implemented/unknown");
			}
		}
		else if (needsStorageHazardBarrier)
		{

			memoryBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
			memoryBarrier.pNext = NULL;
			memoryBarrier.srcAccessMask = yaptUsageAccessToVkAccess(usageFrom, accessFlagsFrom);
			memoryBarrier.dstAccessMask = yaptUsageAccessToVkAccess(usageTo, accessFlagsTo);
			mask |= GENERATED_BARRIER_TYPE_MEMORY;
		}
		return mask;
		
	}
	
	
}