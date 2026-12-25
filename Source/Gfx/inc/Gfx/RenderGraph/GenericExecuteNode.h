#pragma once
#include "CustomNode.h"
#include <Gfx/GfxTypes.h>

namespace YAPT
{
	class RenderGraph;
	class RenderGraphImpl;
	class GenericExecuteNode : public CustomNode
	{
		friend class RenderGraphImpl;
	public:


	protected:
		GenericExecuteNode(const char* name, RenderGraphImpl* graph, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions);
		virtual ~GenericExecuteNode();
	};
}
