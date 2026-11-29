#pragma once
#include "CustomNode.h"
#include <Gfx/GfxApi.h>

namespace YAPT
{

	class RenderGraph;
	class RenderGraphBase;
	class GFX_MODULE_INTERFACE SwapChainNode : public CustomNode
	{
		friend class RenderGraphBase;
	public:
		void setSwapChain(SwapChainHandle swapChain) { m_swapChain = swapChain; }
		virtual void renderGraphAfterSubmit();
		
	protected:

		SwapChainNode(const char* name, RenderGraphBase* graph, RenderGraphNodeSlotDefinition* definitions, size_t definitionCount);
		
		virtual ~SwapChainNode() 
		{
		}

		SwapChainHandle m_swapChain;

	};

}