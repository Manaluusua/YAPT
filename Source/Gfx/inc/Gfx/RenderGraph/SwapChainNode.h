#pragma once
#include "CustomNode.h"
#include <Gfx/GfxApi.h>

namespace YAPT
{

	class RenderGraph;
	class RenderGraphImpl;
	class SwapChainNode : public CustomNode
	{
		friend class RenderGraphImpl;
	public:
		void setSwapChain(SwapChainHandle swapChain) { m_swapChain = swapChain; }
		virtual void renderGraphAfterSubmit();
		
	protected:

		SwapChainNode(const char* name, RenderGraphImpl* graph, RenderGraphNodeSlotDefinition* definitions, size_t definitionCount);
		
		virtual ~SwapChainNode() 
		{
		}

		SwapChainHandle m_swapChain;

	};

}