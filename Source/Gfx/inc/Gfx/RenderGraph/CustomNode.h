#pragma once

#include "RenderGraphNode.h"

namespace YAPT
{
	class GFX_MODULE_INTERFACE CustomNode : public RenderGraphNode
	{
		friend class RenderGraphBase;
	protected:
		virtual void renderGraphExecutionBegin() {};
		virtual void renderGraphExecutionEnd() {};
		virtual void renderGraphAfterSubmit() {};

		CustomNode(const char* name, RenderGraphBase* graph, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions);
		virtual ~CustomNode();
	};

	
}
