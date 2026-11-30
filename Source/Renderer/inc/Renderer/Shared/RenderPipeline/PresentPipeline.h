#pragma once

#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <Renderer/Shared/RenderPipeline/CopyTextureStage.h>

namespace YAPT
{
	//renderer owned: copies the output pipeline's FinalColor (RGBA8_SRGB) to the swapchain, black when there is no output
	class PresentPipeline final : public RenderPipelineBase
	{
	public:
		PresentPipeline();
		virtual ~PresentPipeline();

		//bound to the graph every prepare, the output pipeline may reallocate it in its own prepare
		void setSource(TextureHandle source) { m_source = source; }
		void setSwapChain(SwapChainHandle swapChain) { m_swapChain = swapChain; }

		virtual void initialize(const InitializeContext& cntx) override;
		virtual JobHandle prepare(const PrepareContext& cntx) override;

	protected:
		virtual void createStages() override;
		virtual void connectStages() override;
		virtual void afterRenderGraphCompiled() override;

	private:
		CopyTextureStage* m_copyStage;
		RenderStage* m_swapChainStage;
		RenderGraphResourceId m_sourceResource;
		TextureHandle m_source;
		TextureHandle m_black;
	};
}
