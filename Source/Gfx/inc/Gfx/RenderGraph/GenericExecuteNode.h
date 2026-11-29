#pragma once
#include "CustomNode.h"
#include <Gfx/GfxTypes.h>

namespace YAPT
{
	class RenderGraph;
	class RenderGraphBase;
	class GFX_MODULE_INTERFACE GenericExecuteNode : public CustomNode
	{
		friend class RenderGraphBase;
	public:


	protected:
		GenericExecuteNode(const char* name, RenderGraphBase* graph, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions);
		virtual ~GenericExecuteNode();
	};
}
