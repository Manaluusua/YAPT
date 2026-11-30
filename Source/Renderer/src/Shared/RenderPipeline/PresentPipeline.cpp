#include <Renderer/Shared/RenderPipeline/PresentPipeline.h>
#include <Renderer/Shared/RenderPipeline/SwapChainStage.h>

namespace YAPT
{
	PresentPipeline::PresentPipeline()
		:m_copyStage(nullptr),
		m_swapChainStage(nullptr),
		m_sourceResource(INVALID_RENDERGRAPH_RESOURCEID),
		m_source(YAPT_NULL_HANDLE)
	{
	}

	PresentPipeline::~PresentPipeline()
	{
	}

	void PresentPipeline::createStages()
	{
		m_copyStage = new CopyTextureStage(ResourceFormat::UNKNOWN, ResourceFormat::RGBA8_SRGB);
		m_swapChainStage = createSwapChainStage();

		addRenderStage(m_copyStage);
		addRenderStage(m_swapChainStage);

		m_numberOfCommandBuffers = 1;
	}

	void PresentPipeline::connectStages()
	{
		m_swapChainStage->setInputConnection(SwapChainStage::SWAPCHAIN_STAGE_CONNECTION_COLOR, m_copyStage->getOutputConnection(CopyTextureStage::COPYTEXTURE_STAGE_CONNECTION_DESTINATION));
	}

	void PresentPipeline::afterRenderGraphCompiled()
	{
		RenderStageConnection source = m_copyStage->getSourceSlot();
		m_sourceResource = getRenderGraph()->getRenderGraphResourceIdUsedInSlot(source.node->getSortedIndex(), source.slot);
	}

	JobHandle PresentPipeline::prepare(const PrepareContext& cntx)
	{
		JobHandle h = RenderPipelineBase::prepare(cntx);
		getRenderGraph()->setRenderGraphResourceTexture(m_sourceResource, m_source);
		return h;
	}
}
