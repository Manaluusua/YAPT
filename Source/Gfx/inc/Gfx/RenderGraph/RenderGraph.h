#ifndef YAPT_SHARED_RENDERGRAPH_H
#define YAPT_SHARED_RENDERGRAPH_H
#include <Gfx/GfxTypes.h>
#include "RenderGraphNode.h"
#include "RaytraceNode.h"
#include "RenderNode.h"
#include "ComputeNode.h"
#include "CustomNode.h"
#include "SwapChainNode.h"
#include "GenericExecuteNode.h"

namespace YAPT
{
	class JobScheduler;

	//created and destroyed through Gfx::createRenderGraph/destroyRenderGraph
	class RenderGraph
	{
	public:
		virtual ~RenderGraph() {}

		virtual RenderNode* createRenderNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name = nullptr) = 0;
		virtual ComputeNode* createComputeNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name = nullptr) = 0;
		virtual RaytraceNode* createRayTraceNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name = nullptr) = 0;
		virtual GenericExecuteNode* createGenericExecuteNode(size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions, RenderGraphNodeExecutionCallback callback, void* usrData, const char* name = nullptr) = 0;
		virtual SwapChainNode* createSwapChainNode(const char* name = nullptr) = 0;

		virtual bool createEdge(RenderGraphNode* fromNode, size_t fromSlot, RenderGraphNode* toNode, size_t toSlot, uint32_t toArrayOffset = 0, uint32_t toMipOffset = 0) = 0;

		virtual RenderGraphResourceId getRenderGraphResourceIdUsedInSlot(size_t nodeIndex, size_t slot) const = 0;
		virtual const RenderGraphResourceDescription& getRenderGraphResourceDescription(RenderGraphResourceId id) const = 0;
		virtual void markExtraUsageFlagsForResource(RenderGraphResourceId id, ResourceUsage usage) = 0;
		//before compile: the slot's contents are read after the graph (another graph, readback), so they have to be kept
		virtual void markSlotUsedAfterGraph(RenderGraphNode* node, size_t slot) = 0;

		virtual void setRenderGraphResourceBuffers(RenderGraphResourceId id, BufferHandle* handles, size_t handleCount) = 0;
		virtual void setRenderGraphResourceTextures(RenderGraphResourceId id, TextureHandle* handles, size_t handleCount) = 0;

		virtual void getBuffersForResourceId(RenderGraphResourceId id, const BufferHandle*& handles, size_t& handleCount) = 0;
		virtual void getTexturesForResourceId(RenderGraphResourceId id, const TextureHandle*& handles, size_t& handleCount) = 0;

		virtual BufferHandle* getBuffersFromNodeSlot(size_t nodeIndex, size_t slot, size_t& countOut) = 0;
		virtual TextureViewHandle* getTextureViewsFromNodeSlot(size_t nodeIndex, size_t slot, size_t& countOut) = 0;

		virtual void compile() = 0;

		//invalidates all node/edge pointers and resource ids
		virtual void reset() = 0;

		virtual void setupScheduling(size_t numberOfCommandBuffers) = 0;

		virtual size_t getNodeCount() const = 0;
		virtual RenderGraphNode** getNodes() = 0;

		virtual void prepareExecution(JobScheduler* jobScheduler) = 0;
		virtual void recordCommandBuffers(const CommandBufferHandle*& buffersOut, size_t& countOut) = 0;
		virtual void afterSubmit() = 0;

		virtual GfxApiHandle getGfxApiHandle() const = 0;

		virtual bool isResourceBoundThisFrame(RenderGraphResourceId id) const = 0;

		void setRenderGraphResourceBuffer(RenderGraphResourceId id, BufferHandle handle)
		{
			setRenderGraphResourceBuffers(id, &handle, 1);
		}
		void setRenderGraphResourceTexture(RenderGraphResourceId id, TextureHandle handle)
		{
			setRenderGraphResourceTextures(id, &handle, 1);
		}

		BufferHandle getBufferForResourceId(RenderGraphResourceId id)
		{
			const BufferHandle* handles = nullptr;
			size_t handleCount = 0;
			getBuffersForResourceId(id, handles, handleCount);
			if (handleCount == 0) return YAPT_NULL_HANDLE;
			return *handles;
		}
		TextureHandle getTextureForResourceId(RenderGraphResourceId id)
		{
			const TextureHandle* handles = nullptr;
			size_t handleCount = 0;
			getTexturesForResourceId(id, handles, handleCount);
			if (handleCount == 0) return YAPT_NULL_HANDLE;
			return *handles;
		}

		BufferHandle getBufferFromNodeSlot(size_t nodeIndex, size_t slot)
		{
			size_t c;
			BufferHandle* handles = getBuffersFromNodeSlot(nodeIndex, slot, c);
			if (c == 0) return YAPT_NULL_HANDLE;
			return handles[0];
		}
		TextureViewHandle getTextureViewFromNodeSlot(size_t nodeIndex, size_t slot)
		{
			size_t c;
			TextureViewHandle* handles = getTextureViewsFromNodeSlot(nodeIndex, slot, c);
			if (c == 0) return YAPT_NULL_HANDLE;
			return handles[0];
		}
	};
}

#endif
