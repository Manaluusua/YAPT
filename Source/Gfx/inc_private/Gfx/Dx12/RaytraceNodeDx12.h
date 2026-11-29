#pragma once

#include <Gfx/RenderGraph/RaytraceNode.h>

namespace YAPT
{
	class RenderGraphDx12;
	class RaytraceNodeDx12 final : public RaytraceNode
	{
		friend class RenderGraphDx12;
	public:

	private:
		RaytraceNodeDx12(const char* name, RenderGraphBase* graph, size_t numberOfConnectionSlots, const RenderGraphNodeSlotDefinition* slotDefinitions);
		virtual ~RaytraceNodeDx12();
	};
}
