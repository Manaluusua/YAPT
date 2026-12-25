#include <Renderer/Shared/RenderPipeline/PresentPipeline.h>
#include <Renderer/Shared/RenderPipeline/SwapChainStage.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>

namespace YAPT
{
	PresentPipeline::PresentPipeline()
		:m_copyStage(nullptr),
		m_swapChainStage(nullptr),
		m_sourceResource(INVALID_RENDERGRAPH_RESOURCEID),
		m_source(YAPT_NULL_HANDLE),
		m_black(YAPT_NULL_HANDLE)
	{
	}

	PresentPipeline::~PresentPipeline()
	{
	}

	void PresentPipeline::initialize(const InitializeContext& cntx)
	{
		RenderPipelineBase::initialize(cntx);

		TextureDesc desc(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA8_SRGB, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, 1, 1, 1, 1);
		m_black = m_pipelineLifetimeResources->requestTexture(desc, "Present Black");
		const uint8_t black[] = { 0u, 0u, 0u, 255u };
		const TextureDataDefinition data = { sizeof(black), black };
		Gfx::uploadTexture(m_gfxHandle, m_black, 0, 1, 0, 1, &data, GpuUploadStage::BEFORE_RENDER);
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
		getRenderGraph()->setRenderGraphResourceTexture(m_sourceResource, m_source != YAPT_NULL_HANDLE ? m_source : m_black);
		return h;
	}
}
