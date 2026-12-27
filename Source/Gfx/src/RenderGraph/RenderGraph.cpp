#include <Gfx/RenderGraph/RenderGraphImpl.h>
#include <Gfx/GfxBasicTypesUtility.h>

#include <algorithm>
#include <bitset>

#include <Common/JobScheduler.h>
#include <Common/Profiler.h>
#include <array>

#if defined(DEBUG) || defined(_DEBUG) 
	#define ENABLE_GRAPH_SANITY_CHECKS
#endif

namespace YAPT
{
	RenderGraphImpl::RenderGraphImpl(GfxApiHandle h)
		:m_gfxHandle(h),
		m_cmdBufferPool(YAPT_NULL_HANDLE),
		m_numberOfCmdBuffersPerFrame(0),
		m_cmdBufferPoolSize(0),
		m_executionPhase(ExecutionPhase::IDLE)
	{

	}

	RenderGraphImpl::~RenderGraphImpl()
	{
		m_resourceRequirements.reset();

		destroyNodesAndEdges();

		Gfx::destroyCommandBufferPool(m_gfxHandle, m_cmdBufferPool);
	}

	void RenderGraphImpl::destroyNodesAndEdges()
	{
		for (size_t i = 0; i < m_nodes.size(); ++i)
		{
			m_nodes[i]->~RenderGraphNode();
		}
		m_nodes.clear();
		m_customNodes.clear();

		m_graphArena.reset();
	}

	void RenderGraphImpl::reset()
	{
		assert(m_executionPhase == ExecutionPhase::IDLE);

		destroyNodesAndEdges();
		m_resourceRequirements.reset();
	}


	RenderNode* RenderGraphImpl::createRenderNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name)
	{
#ifdef ENABLE_GRAPH_SANITY_CHECKS
		assert(areRenderGraphNodeDefinitionsSane(numberOfConnectionSlots, slotDefinitions));
#endif
		RenderNode* node = createRenderNodeInternal(name, numberOfConnectionSlots, slotDefinitions);
		node->setCallback(callback, usrData);
		registerNode(node);
		return node;
	}
	ComputeNode* RenderGraphImpl::createComputeNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name)
	{
#ifdef ENABLE_GRAPH_SANITY_CHECKS
		assert(!containsRenderTargets(numberOfConnectionSlots, slotDefinitions));
		assert(areRenderGraphNodeDefinitionsSane(numberOfConnectionSlots, slotDefinitions));
#endif
		ComputeNode* node = createComputeNodeInternal(name, numberOfConnectionSlots, slotDefinitions);
		node->setCallback(callback, usrData);
		registerNode(node);
		return node;
	}
	RaytraceNode* RenderGraphImpl::createRayTraceNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name)
	{
#ifdef ENABLE_GRAPH_SANITY_CHECKS
		assert(!containsRenderTargets(numberOfConnectionSlots, slotDefinitions));
		assert(areRenderGraphNodeDefinitionsSane(numberOfConnectionSlots, slotDefinitions));
#endif
		RaytraceNode* node = createRayTraceNodeInternal(name, numberOfConnectionSlots, slotDefinitions);
		node->setCallback(callback, usrData);
		registerNode(node);
		return node;
	}

	GenericExecuteNode* RenderGraphImpl::createGenericExecuteNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name)
	{
#ifdef ENABLE_GRAPH_SANITY_CHECKS
		assert(!containsRenderTargets(numberOfConnectionSlots, slotDefinitions));
		assert(areRenderGraphNodeDefinitionsSane(numberOfConnectionSlots, slotDefinitions));
#endif
		GenericExecuteNode* node = new (allocateNodeMemory<GenericExecuteNode>()) GenericExecuteNode(name, this, numberOfConnectionSlots, slotDefinitions);
		node->setCallback(callback, usrData);
		registerCustomNode(node);
		return node;
	}

	SwapChainNode* RenderGraphImpl::createSwapChainNode(const char* name)
	{
		SwapChainNode* sn = createSwapChainNodeInternal(name);
		registerCustomNode(sn);
		return sn;
	}

	void RenderGraphImpl::registerNode(RenderGraphNode* node)
	{
		node->setCreationIndex(m_nodes.size());
		m_nodes.push_back(node);
	}

	void RenderGraphImpl::registerCustomNode(CustomNode* node)
	{
		registerNode(node);
		m_customNodes.push_back(node);
	}

	bool RenderGraphImpl::containsRenderTargets(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions)
	{
		for (size_t i = 0; i < numberOfConnectionSlots; ++i)
		{
			if ((slotDefinitions[i].resourceDescription.resourceUsage & RESOURCE_USAGE_RENDER_TARGET_TEXTURE) != 0 || (slotDefinitions[i].resourceDescription.resourceUsage & RESOURCE_USAGE_DEPTH_STENCIL_TEXTURE))
			{
				return true;
			}
		}

		return false;
	}

	bool RenderGraphImpl::createEdge(RenderGraphNode* fromNode, size_t fromSlot, RenderGraphNode* toNode, size_t toSlot, uint32_t toArrayOffset, uint32_t toMipOffset)
	{
#ifdef ENABLE_GRAPH_SANITY_CHECKS
		if (!isEdgeValid(fromNode, fromSlot, toNode, toSlot, toArrayOffset, toMipOffset))
		{
			assert(false && "Invalid edge detected");
			return false;
		}
#endif
		RenderGraphNodeEdge* edge = m_graphArena.create<RenderGraphNodeEdge>();
		edge->fromNode = fromNode;
		edge->fromSlot = fromSlot;
		edge->toNode = toNode;
		edge->toSlot = toSlot;
		edge->toArrayOffset = toArrayOffset;
		edge->toMipOffset = toMipOffset;

		edge->nextInToSlot = nullptr;
		edge->nextOutFromSlot = nullptr;

		fromNode->addEdge(edge);
		toNode->addEdge(edge);

		return true;
	}

	bool RenderGraphImpl::isEdgeValid(RenderGraphNode* fromNode, size_t fromSlot, RenderGraphNode* toNode, size_t toSlot, size_t toArrayOffset, size_t toMipOffset)
	{

		if (fromNode == toNode)
		{
			return false;
		}

		if (fromNode->getNumberOfSlots() <= fromSlot)
		{
			return false;
		}

		if (toNode->getNumberOfSlots() <= toSlot)
		{
			return false;
		}



		return true;
	}

	bool RenderGraphImpl::areRenderGraphNodeDefinitionsSane(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions)
	{
		for (size_t i = 0; i < numberOfConnectionSlots; ++i)
		{
			std::bitset<sizeof(uint32_t)*8> bits(slotDefinitions[i].resourceDescription.resourceUsage);
			if (bits.count() > 1 && slotDefinitions[i].resourceDescription.resourceUsage != RESOURCE_USAGE_DEPTH_STENCIL_TEXTURE)
			{
				YAPT_LOG_FATAL_ERROR("Tried to give a resource more than one usage in node slot %s, %d", __FILE__, __LINE__);
				return false;
			}

			if (slotDefinitions[i].clearFrequency != RenderNodeClearFrequency::NONE)
			{
				bool clearAllowed = false;
				ResourceUsage allowedClearUsages = RESOURCE_USAGE_RENDER_TARGET_TEXTURE | RESOURCE_USAGE_STENCIL_TEXTURE | RESOURCE_USAGE_DEPTH_TEXTURE;
				
				if ((slotDefinitions[i].resourceDescription.resourceUsage & allowedClearUsages) == 0)
				{
					YAPT_LOG_FATAL_ERROR("Tried to clear a resource with usage not compatible with clearing (not rendertarget or depth stencil) in node slot %s, %d", __FILE__, __LINE__);
					return false;
				}

			}

		}


		return true;
	}


	RenderGraphResourceId RenderGraphImpl::getRenderGraphResourceIdUsedInSlot(size_t nodeIndex, size_t slot) const
	{
		return m_resourceRequirements.getRenderGraphResourceIndex(nodeIndex, slot);
	}

	const RenderGraphResourceDescription& RenderGraphImpl::getRenderGraphResourceDescription(RenderGraphResourceId id) const
	{
		return m_resourceRequirements.getRenderGraphResourceDescription(id);
	}

	void RenderGraphImpl::markExtraUsageFlagsForResource(RenderGraphResourceId id, ResourceUsage usage)
	{
		m_resourceRequirements.addExtraUsageFlagsforResource(id, usage);
	}

	void RenderGraphImpl::markSlotUsedAfterGraph(RenderGraphNode* node, size_t slot)
	{
		assert(slot < node->m_numberOfSlots);
		RenderGraphNodeSlotDefinition& def = node->m_slotDefinitions[slot];
		def.flags = (RenderGraphNodeSlotFlags)(def.flags | RGNS_FLAG_ALWAYS_REQUIRE_STORE);
	}

	void RenderGraphImpl::setRenderGraphResourceBuffers(RenderGraphResourceId id, BufferHandle* handles, size_t handleCount)
	{
		if (getRenderGraphResourceDescription(id).resourceDimensions != ResourceDimension::BUFFER)
		{
			YAPT_LOG_FATAL_ERROR("Tried to set buffer resource to a texture slot! %s, %d", __FILE__, __LINE__)
		}
		m_boundRenderGraphResources[id].type = BoundResourceType::BUFFER;
		m_boundRenderGraphResources[id].bufferHandles.assign(handles, handles + handleCount);
		m_boundRenderGraphResources[id].boundInThisFrame = true;

		//generate resource views for the bound resource
		const NodeSlotIdentifier* nodeSlotIdentifiers;
		size_t numberOfNodeSlotIdentifiers;
		m_resourceRequirements.getNodeSlotsUsingResource(id, nodeSlotIdentifiers, numberOfNodeSlotIdentifiers);
		for (size_t i = 0; i < numberOfNodeSlotIdentifiers; ++i)
		{
			RenderGraphResourceView& view = m_resourceDataPerNodeSlot[nodeSlotIdentifiers[i].sortedNodeIndex].resourceViewPerSlot[nodeSlotIdentifiers[i].slotIndex];
			view.type = BoundResourceType::BUFFER;
			view.bufferHandles.assign(handles, handles + handleCount);

		}
		
	}

	void RenderGraphImpl::getBuffersForResourceId(RenderGraphResourceId id, const BufferHandle*& handles, size_t& handleCount)
	{
		const RenderGraphResourceBindings& bindings = m_boundRenderGraphResources[id];
		if (bindings.type == BoundResourceType::BUFFER)
		{
			handles = bindings.bufferHandles.data();
			handleCount = bindings.bufferHandles.size();
		}
		else
		{
			handles = nullptr;
			handleCount = 0;
		}
	}
	void RenderGraphImpl::getTexturesForResourceId(RenderGraphResourceId id, const TextureHandle*& handles, size_t& handleCount)
	{
		const RenderGraphResourceBindings& bindings = m_boundRenderGraphResources[id];
		if (bindings.type == BoundResourceType::TEXTURE)
		{
			handles = bindings.textureHandles.data();
			handleCount = bindings.textureHandles.size();
		}
		else
		{
			handles = nullptr;
			handleCount = 0;
		}
	}

	bool RenderGraphImpl::isResourceBoundThisFrame(RenderGraphResourceId id) const
	{
		return m_boundRenderGraphResources[id].boundInThisFrame;
	}
	 
	void RenderGraphImpl::setRenderGraphResourceTextures(RenderGraphResourceId id, TextureHandle* handles, size_t handleCount)
	{
		if (getRenderGraphResourceDescription(id).resourceDimensions == ResourceDimension::BUFFER)
		{
			YAPT_LOG_FATAL_ERROR("Tried to set texture resource to a buffer slot! %s, %d", __FILE__, __LINE__)
		}

		m_boundRenderGraphResources[id].type = BoundResourceType::TEXTURE;
		m_boundRenderGraphResources[id].textureHandles.assign(handles, handles + handleCount);;
		m_boundRenderGraphResources[id].boundInThisFrame = true;

		//generate resource views for the bound resource
		const RenderGraphResourceDescription& resDesc = m_resourceRequirements.getRenderGraphResourceDescription(id);
		const NodeSlotIdentifier* nodeSlotIdentifiers;
		size_t numberOfNodeSlotIdentifiers;
		m_resourceRequirements.getNodeSlotsUsingResource(id, nodeSlotIdentifiers, numberOfNodeSlotIdentifiers);
		for (size_t i = 0; i < numberOfNodeSlotIdentifiers; ++i)
		{
			TextureViewDesc texViewDesc;
			const RenderGraphResourceUsage& usage = m_resourceRequirements.getRenderGraphResourceUsage(nodeSlotIdentifiers[i].sortedNodeIndex, nodeSlotIdentifiers[i].slotIndex);
			createTextureViewDesc(resDesc, usage, texViewDesc);
		
			RenderGraphResourceView& view = m_resourceDataPerNodeSlot[nodeSlotIdentifiers[i].sortedNodeIndex].resourceViewPerSlot[nodeSlotIdentifiers[i].slotIndex];
			view.type = BoundResourceType::TEXTURE;
		
			view.textureViews.clear();
			view.textureViews.reserve(handleCount);
		
			for (size_t k = 0; k < handleCount; ++k)
			{
				view.textureViews.push_back(Gfx::getTextureView(m_gfxHandle, handles[k], texViewDesc));
			}
		}

		
	}

	BufferHandle* RenderGraphImpl::getBuffersFromNodeSlot(size_t nodeIndex, size_t slot, size_t& countOut)
	{
		assert(nodeIndex < m_resourceDataPerNodeSlot.size());
		assert(slot < m_resourceDataPerNodeSlot[nodeIndex].resourceViewPerSlot.size());
		RenderGraphResourceView& view = m_resourceDataPerNodeSlot[nodeIndex].resourceViewPerSlot[slot];
		if (view.type != BoundResourceType::BUFFER)
		{
			YAPT_LOG_FATAL_ERROR("Tried to get buffer resource from a texture or unassigned slot! %s, %d", __FILE__, __LINE__);
			countOut = 0;
			return YAPT_NULL_HANDLE;
		}
		countOut = view.bufferHandles.size();
		return view.bufferHandles.data();

	}
	TextureViewHandle* RenderGraphImpl::getTextureViewsFromNodeSlot(size_t nodeIndex, size_t slot, size_t& countOut)
	{
		assert(nodeIndex < m_resourceDataPerNodeSlot.size());
		assert(slot < m_resourceDataPerNodeSlot[nodeIndex].resourceViewPerSlot.size());
		RenderGraphResourceView& view = m_resourceDataPerNodeSlot[nodeIndex].resourceViewPerSlot[slot];
		if (view.type != BoundResourceType::TEXTURE)
		{
			YAPT_LOG_FATAL_ERROR("Tried to get texture resource from a buffer or unassigned slot! %s, %d", __FILE__, __LINE__);
			countOut = 0;
			return YAPT_NULL_HANDLE;
		}
		countOut = view.textureViews.size();
		return view.textureViews.data();
	}


	void RenderGraphImpl::createTextureViewDesc(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& usage, TextureViewDesc& textureViewDescOut)
	{
		textureViewDescOut.format = usage.resourceDescription.resourceFormat;
		textureViewDescOut.dimensions = usage.resourceDescription.resourceDimensions;
		textureViewDescOut.mipOffset = usage.mipOffset;
		textureViewDescOut.mipCount = usage.resourceDescription.mipCount;
		textureViewDescOut.arraySliceOffset = usage.arraySliceOffset;
		textureViewDescOut.arraySliceCount = usage.resourceDescription.arraySliceCount;
		textureViewDescOut.resourceUsage = usage.resourceDescription.resourceUsage;
	}

	bool RenderGraphImpl::isUsingFullResource(const RenderGraphResourceDescription& resourceDesc, const RenderGraphResourceUsage& to) const
	{

		bool isFullResource = to.mipOffset == 0
			&& to.arraySliceOffset == 0
			&& resourceDesc.arraySliceCount == to.resourceDescription.arraySliceCount
			&& resourceDesc.mipCount == to.resourceDescription.mipCount;


		return isFullResource;
	}

	const ResourceStateDescription& RenderGraphImpl::getLastStateForResource(RenderGraphResourceId resourceId)
	{
		return m_lastStateInGraph[resourceId];
	}


	void RenderGraphImpl::compile()
	{
		assert(m_executionPhase == ExecutionPhase::IDLE);

		for (size_t i = 0; i < m_nodes.size(); ++i)
		{
			m_nodes[i]->flattenEdges();
		}

		sortNodes();

		for (size_t i = 0; i < m_nodes.size(); ++i)
		{
			m_nodes[i]->setSortedIndex(i);
		}
		
		m_resourceRequirements.resolve(m_nodes.data(), m_nodes.size());

		m_boundRenderGraphResources.resize(m_resourceRequirements.getNumberOfRenderGraphResourceDescriptions());
		for (RenderGraphResourceBindings& bindings : m_boundRenderGraphResources)
		{
			bindings.type = BoundResourceType::UNASSIGNED;
			bindings.textureHandles.clear();
			bindings.bufferHandles.clear();
			bindings.boundInThisFrame = true;
		}

		m_lastStateInGraph.resize(m_resourceRequirements.getNumberOfRenderGraphResourceDescriptions());
		for (size_t resourceId = 0; resourceId < m_lastStateInGraph.size(); ++resourceId)
		{

			const NodeSlotIdentifier* nodeSlotIdentifiers;
			size_t numberOfNodeSlotIdentifiers;
			m_resourceRequirements.getNodeSlotsUsingResource(resourceId, nodeSlotIdentifiers, numberOfNodeSlotIdentifiers);

			const NodeSlotIdentifier& nodeSlot = nodeSlotIdentifiers[numberOfNodeSlotIdentifiers - 1];

			const RenderGraphResourceUsage& usage = m_resourceRequirements.getRenderGraphResourceUsage(nodeSlot.sortedNodeIndex, nodeSlot.slotIndex);

			m_lastStateInGraph[resourceId].accessFlags = usage.resourceDescription.accessFlags;
			m_lastStateInGraph[resourceId].resourceUsage = usage.resourceDescription.resourceUsage;
			m_lastStateInGraph[resourceId].shaderStagesUsedIn = usage.resourceDescription.shaderStages;
		}

		m_resourceDataPerNodeSlot.resize(m_nodes.size());
		for (size_t i = 0; i < m_resourceDataPerNodeSlot.size(); ++i)
		{
			Vector<RenderGraphResourceView>& views = m_resourceDataPerNodeSlot[i].resourceViewPerSlot;
			views.resize(m_nodes[i]->getNumberOfSlots());
			for (RenderGraphResourceView& view : views)
			{
				view.type = BoundResourceType::UNASSIGNED;
				view.textureViews.clear();
				view.bufferHandles.clear();
			}
		}

		//clears
		m_clearsPerNode.resize(m_nodes.size());
		for(size_t i = 0; i < m_nodes.size(); ++i)
		{
			RenderGraphNode* node = m_nodes[i];
			m_clearsPerNode[i].slotsToClear.clear();
			for (size_t slotIndex = 0; slotIndex < node->getNumberOfSlots(); ++slotIndex)
			{
				const RenderGraphNodeSlotDefinition& def = node->getNodeSlotResourceDefinition(slotIndex);
				if (def.clearFrequency == RenderNodeClearFrequency::ALWAYS)
				{
					m_clearsPerNode[i].slotsToClear.push_back(slotIndex);
				}
			}
			
		}

		resolveGraphDependenciesInternal();

		for (size_t i = 0; i < m_nodes.size(); ++i)
		{
			m_nodes[i]->renderGraphCompilationComplete();
		}
	}


	void RenderGraphImpl::createNodeSchedule()
	{
		size_t nodeCount = getNodeCount();
		size_t groupCount = m_numberOfCmdBuffersPerFrame;

		assert(nodeCount > 0);

		size_t nodesPerGroup = nodeCount / groupCount;
		size_t extraNodes = nodeCount % groupCount;

		size_t groupsPerCmdBuffer = groupCount / m_numberOfCmdBuffersPerFrame;
		size_t extraGroups = groupCount % m_numberOfCmdBuffersPerFrame;

		size_t cmdBuffersToUse = std::min(m_numberOfCmdBuffersPerFrame, groupCount);


		m_scheduledRenderGraphNodeGroups.resize(cmdBuffersToUse);

		size_t currentNodeIndex = 0;

		for (size_t bufferIndex = 0; bufferIndex < cmdBuffersToUse; ++bufferIndex)
		{

			ScheduledRenderNodesPerBuffer& perBufferInfo = m_scheduledRenderGraphNodeGroups[bufferIndex];

			size_t currentGroupCount = groupsPerCmdBuffer;
			if (extraGroups > 0)
			{
				currentGroupCount += 1;
				--extraGroups;
			}

			perBufferInfo.renderNodeSequence.resize(currentGroupCount);

			for (size_t groupIndex = 0; groupIndex < currentGroupCount; ++groupIndex)
			{
				size_t currentNodeCount = nodesPerGroup;
				if (extraNodes > 0)
				{
					++currentNodeCount;
					--extraNodes;
				}

				RenderNodeSequence& seq = perBufferInfo.renderNodeSequence[groupIndex];
				seq.offset = currentNodeIndex;
				seq.count = currentNodeCount;
				currentNodeIndex += currentNodeCount;
			}

		}
	}

	void RenderGraphImpl::beginExecution()
	{
		for (CustomNode* cNode : m_customNodes)
		{
			cNode->renderGraphExecutionBegin();
		}
	}

	void RenderGraphImpl::setupScheduling(size_t numberOfCommandBuffers)
	{
		if (m_cmdBufferPool == YAPT_NULL_HANDLE || m_cmdBufferPoolSize != numberOfCommandBuffers)
		{
			if (m_cmdBufferPool != YAPT_NULL_HANDLE)
			{
				Gfx::destroyCommandBufferPool(m_gfxHandle, m_cmdBufferPool);
			}

			size_t queueIndex = Gfx::getQueueId(getGfxApiHandle(), QueueType::QUEUE_TYPE_GRAPHICS);
			m_cmdBufferPool = Gfx::createCommandBufferPool(m_gfxHandle, numberOfCommandBuffers, queueIndex, nullptr);
			m_cmdBufferPoolSize = numberOfCommandBuffers;
		}

		size_t nodeCount = getNodeCount();
		m_numberOfCmdBuffersPerFrame = numberOfCommandBuffers > nodeCount ? nodeCount : numberOfCommandBuffers;

		createNodeSchedule();

	}

	void RenderGraphImpl::prepareExecution(JobScheduler* threadPool)
	{
		YAPT_PROFILE_FUNCTION();
		assert(m_executionPhase == ExecutionPhase::IDLE);

		//sync barriers and resource states
		{
			m_barriersJob.rg = this;
			m_barriersJob.resourceIdsResolved = 0;
			m_barriersJob.numberOfResourceIds = m_boundRenderGraphResources.size();

			auto barriersJob = [](void* usrData)
			{
				ResolveBarriersJob* j = static_cast<ResolveBarriersJob*>(usrData);
				RenderGraphImpl* rg = j->rg;

				while (true)
				{
					size_t ind = j->resourceIdsResolved.fetch_add(1);
					if (ind >= j->numberOfResourceIds) return;
					RenderGraphResourceId currentResourceID = (RenderGraphResourceId)ind;
					if (rg->isResourceBoundThisFrame(currentResourceID))
					{
						rg->resolveResourcesBound(currentResourceID);
					}
					else
					{
						rg->resolveResourcesEnteringGraph(currentResourceID);
					}

					rg->setResourcesStateAfterGraph(currentResourceID);
				}
			};

			constexpr uint32_t NUM_TASKS = 8;
			std::array<JobHandle, NUM_TASKS> deps;

			for (uint32_t i = 0; i < NUM_TASKS; ++i)
			{
				deps[i] = threadPool->submit(barriersJob, &m_barriersJob);
			}

			threadPool->wait(threadPool->combineDependencies(deps.data(), deps.size()));
		}

		afterPrepareExecution();

		m_executionPhase = ExecutionPhase::PREPARED;
	}

	void RenderGraphImpl::recordCommandBuffers(const CommandBufferHandle*& buffersOut, size_t& countOut)
	{
		YAPT_PROFILE_FUNCTION();
		assert(m_executionPhase == ExecutionPhase::PREPARED);

		m_commandBuffersRecording.resize(m_numberOfCmdBuffersPerFrame);
		RenderGraphNode** nodes = getNodes();
		size_t nodeCount = getNodeCount();

		beginExecution();

		//execute nodes (TODO: multithreaded)
		Gfx::resetCommandPool(m_gfxHandle, m_cmdBufferPool);

		for (size_t cmdBufInd = 0; cmdBufInd < m_numberOfCmdBuffersPerFrame; ++cmdBufInd)
		{
			CommandBufferHandle buff = Gfx::startRecording(m_gfxHandle, m_cmdBufferPool, cmdBufInd);
			m_commandBuffersRecording[cmdBufInd] = buff;

			RenderGraphNodeExecutionContext context;
			context.cmdBuffer = buff;

			for (size_t nodeSequenceIndex = 0; nodeSequenceIndex < m_scheduledRenderGraphNodeGroups[cmdBufInd].renderNodeSequence.size(); ++nodeSequenceIndex)
			{
				const RenderNodeSequence& sequence = m_scheduledRenderGraphNodeGroups[cmdBufInd].renderNodeSequence[nodeSequenceIndex];
				executeNodesInternal(nodes + sequence.offset, sequence.count, context);

			}

			Gfx::stopRecording(m_gfxHandle, buff);
		}

		endExecution();

		buffersOut = m_commandBuffersRecording.data();
		countOut = m_commandBuffersRecording.size();

		m_executionPhase = ExecutionPhase::RECORDED;
	}

	GpuTimerId RenderGraphImpl::beginNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd)
	{
		return Gfx::beginGpuTimer(m_gfxHandle, cmd, getNodeMarkerName(node));
	}

	void RenderGraphImpl::endNodeMarker(RenderGraphNode* node, CommandBufferHandle cmd, GpuTimerId timer)
	{
		if (timer != INVALID_GPU_TIMER)
		{
			Gfx::endGpuTimer(m_gfxHandle, cmd, timer);
		}
	}

	const char* RenderGraphImpl::getNodeMarkerName(const RenderGraphNode* node)
	{
		const char* name = node->getName();
		return name != nullptr && name[0] != '\0' ? name : "Unnamed node";
	}

	void RenderGraphImpl::afterSubmit()
	{
		assert(m_executionPhase == ExecutionPhase::RECORDED);

		afterRenderGraphSubmit();

		m_commandBuffersRecording.clear();

		m_executionPhase = ExecutionPhase::IDLE;
	}

	void RenderGraphImpl::endExecution()
	{
		for (CustomNode* cNode : m_customNodes)
		{
			cNode->renderGraphExecutionEnd();
		}

		for (size_t i = 0; i < m_boundRenderGraphResources.size(); ++i)
		{
			m_boundRenderGraphResources[i].boundInThisFrame = false;
		}
	}

	void RenderGraphImpl::afterRenderGraphSubmit()
	{
		for (CustomNode* cNode : m_customNodes)
		{
			cNode->renderGraphAfterSubmit();
		}
	}

	void RenderGraphImpl::sortNodes()
	{
		const size_t nodeCount = m_nodes.size();

		m_sortScratchRoots.clear();
		m_sortScratchSorted.clear();
		m_sortScratchInputCounts.assign(nodeCount, 0);

		//find roots
		for (size_t i = 0; i < nodeCount; ++i)
		{
			RenderGraphNode* node = m_nodes[i];
			assert(node->getCreationIndex() < nodeCount);

			size_t numberOfInputConnections = 0;

			for (size_t slotIndex = 0; slotIndex < node->getNumberOfSlots(); ++slotIndex)
			{
				numberOfInputConnections += node->getNumberOfInputEdges(slotIndex);
			}

			m_sortScratchInputCounts[node->getCreationIndex()] = numberOfInputConnections;

			if (numberOfInputConnections == 0)
			{
				m_sortScratchRoots.push_back(node);
			}
		}


		while (m_sortScratchRoots.size() > 0)
		{
			RenderGraphNode* node = m_sortScratchRoots.back();
			m_sortScratchRoots.pop_back();
			
			m_sortScratchSorted.push_back(node);

			for (size_t slotIndex = 0; slotIndex < node->getNumberOfSlots(); ++slotIndex)
			{
				for (size_t outputIndex = 0; outputIndex< node->getNumberOfOutputEdges(slotIndex); ++outputIndex)
				{
					const RenderGraphNodeEdge* edge = node->getOutputEdge(slotIndex, outputIndex);
					
					size_t& connectionsCount = m_sortScratchInputCounts[edge->toNode->getCreationIndex()];
					assert(connectionsCount > 0);
					--connectionsCount;
					if (connectionsCount == 0)
					{
						m_sortScratchRoots.push_back(edge->toNode);
					}
				}

			}

		}

#ifdef ENABLE_GRAPH_SANITY_CHECKS
		for (size_t i = 0; i < nodeCount; ++i)
		{
			assert(m_sortScratchInputCounts[i] == 0 && "cycle in the render graph");
		}
#endif


		assert(m_sortScratchSorted.size() == nodeCount);
		std::swap(m_nodes, m_sortScratchSorted);
	}

	size_t RenderGraphImpl::getNumberOfBoundResources(RenderGraphResourceId id) const
	{
		BoundResourceType type = m_boundRenderGraphResources[id].type;
		size_t handleCount = 0;
		switch (type)
		{
		case YAPT::RenderGraphImpl::BoundResourceType::BUFFER:
			handleCount = m_boundRenderGraphResources[id].bufferHandles.size();
			break;
		case YAPT::RenderGraphImpl::BoundResourceType::TEXTURE:
			handleCount = m_boundRenderGraphResources[id].textureHandles.size();
			break;
		default:
			assert(!"unexpected resource type bound");
			break;
		}
		return handleCount;
	}
	
	void RenderGraphImpl::resolveResourcesBound(RenderGraphResourceId id)
	{
		resolveResourcesBoundInternal(id);
	}
	void RenderGraphImpl::resolveResourcesEnteringGraph(RenderGraphResourceId id)
	{
		resolveResourcesEnteringGraphInternal(id);
	}
	void RenderGraphImpl::setResourcesStateAfterGraph(RenderGraphResourceId id)
	{
		setResourcesStateAfterGraphInternal(id);
	}

}