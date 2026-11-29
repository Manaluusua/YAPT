#include <Gfx/Vk/ComputeNodeVk.h>

namespace YAPT
{


	ComputeNodeVk::ComputeNodeVk(const char* name, RenderGraphBase* graph, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions)
		:ComputeNode(name, graph, numberOfConnectionSlots, slotDefinitions)
	{

	}

	ComputeNodeVk::~ComputeNodeVk()
	{

	}
	
}