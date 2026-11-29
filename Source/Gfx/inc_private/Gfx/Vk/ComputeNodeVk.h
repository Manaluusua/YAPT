#pragma once

#include <Gfx/RenderGraph/ComputeNode.h>

namespace YAPT
{
	class RenderGraphVk;
	class ComputeNodeVk final: public ComputeNode
	{
		friend class RenderGraphVk;
	public:
		

	private:
		ComputeNodeVk(const char* name, RenderGraphBase* graph, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions);
		virtual ~ComputeNodeVk();
	};
}
