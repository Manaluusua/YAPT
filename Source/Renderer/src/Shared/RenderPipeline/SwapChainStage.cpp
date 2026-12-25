#include <Renderer/Shared/RenderPipeline/SwapChainStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/CRenderer.h>
namespace YAPT
{
	SwapChainStage::SwapChainStage()
		:m_swapChainNode(nullptr)
	{

	}
	SwapChainStage::~SwapChainStage()
	{

	}

	void SwapChainStage::initialize(const InitializeData& data)
	{

	}
	void SwapChainStage::createNodes()
	{
		m_swapChainNode = getGraph()->createSwapChainNode();
	}
	void SwapChainStage::shutdown()
	{

	}
	void SwapChainStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{

	}
	JobHandle SwapChainStage::prepare(const PrepareData& data)
	{
		m_swapChainNode->setSwapChain(data.swapChain);

		RenderGraphResourceId swapChainResourceId = m_swapChainNode->getRenderGraphResourceIdForSlot(0);

		TextureHandle tex = Gfx::getTextureHandleToNextBackbuffer(getRenderer()->getGfxHandle(), data.swapChain);
		m_swapChainNode->getGraph()->setRenderGraphResourceTexture(swapChainResourceId, tex);
		return {};
	}
	JobHandle SwapChainStage::update(const UpdateData& data)
	{
		return {};
	}

	RenderStageConnection SwapChainStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn{nullptr, size_t(-1)};
		assert(!"Swapchain stage has no outputs");
		return conn;
	}
	void SwapChainStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case SWAPCHAIN_STAGE_CONNECTION_COLOR:
		{
			m_swapChainNode->getGraph()->createEdge(connection.node, connection.slot, m_swapChainNode, 0);
			break;
		}
		default:
			assert(false && "Stage connection id not recognized");
		}
	}

	RenderStage* createSwapChainStage()
	{
		return new SwapChainStage();
	}
}
