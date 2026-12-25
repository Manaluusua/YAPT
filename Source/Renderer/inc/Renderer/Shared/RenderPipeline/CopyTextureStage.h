#ifndef YAPT_SHARED_COPYTEXTURESTAGE_H
#define YAPT_SHARED_COPYTEXTURESTAGE_H

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/CommonDefines.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class CopyTextureStage final : public RenderStage
	{
	public:

		enum CopyTextureStageConnection
		{
			COPYTEXTURE_STAGE_CONNECTION_SOURCE,
			COPYTEXTURE_STAGE_CONNECTION_DESTINATION
		};

		CopyTextureStage(ResourceFormat forceDestinationFormat = ResourceFormat::UNKNOWN, ResourceFormat forceSourceformat = ResourceFormat::UNKNOWN);
		~CopyTextureStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		TextureHandle getDestinationTexture() const { return m_destinationTexture; }
		//sampled input, bind a texture to it when nothing in the graph produces it
		RenderStageConnection getSourceSlot() const { return { m_copyNode, 1 }; }

	private:

		void executeCopy(const RenderGraphNodeExecutionContext& execContext);

		RenderNode* m_copyNode;
		PostProcessGraphicsPassUtility m_copyPass;

		TextureHandle m_destinationTexture;
		ResourceFormat m_destinationFormat;
		ResourceFormat m_sourceFormat;

		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
		bool m_supportReadback;
	};

	RENDERER_MODULE_INTERFACE RenderStage* createCopyTextureStage(ResourceFormat forceDestinationFormat = ResourceFormat::UNKNOWN, ResourceFormat forceSourceformat = ResourceFormat::UNKNOWN);
}
#endif
