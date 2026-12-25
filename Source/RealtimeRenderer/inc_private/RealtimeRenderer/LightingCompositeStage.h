#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;

	//combines RealtimeLightingStage's targets into the lit HDR color, or shows one of them in its debug view
	class LightingCompositeStage final : public RenderStage
	{
	public:

		enum LightingCompositeStageConnection
		{
			LIGHTINGCOMPOSITE_STAGE_CONNECTION_COLOR, //RGBA16 float
			LIGHTINGCOMPOSITE_STAGE_CONNECTION_DIFFUSE, //input
			LIGHTINGCOMPOSITE_STAGE_CONNECTION_SPECULAR, //input
			LIGHTINGCOMPOSITE_STAGE_CONNECTION_SHADING_INFO, //input
			LIGHTINGCOMPOSITE_STAGE_CONNECTION_SCATTERED_DIFFUSE //input, SubsurfaceScatteringStage, replaces the diffuse of pixels with a subsurface id
		};

		LightingCompositeStage(RealtimeSceneResources* sceneResources);
		~LightingCompositeStage();

		void setSubsurfaceEnabled(bool enabled);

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

	private:

		//keep in sync with lightingComposite.frag
		struct PushConstants
		{
			uint32_t debugView;
			uint32_t subsurfaceEnabled;
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		PostProcessGraphicsPassUtility m_pass;
		RenderNode* m_node;
		TextureHandle m_colorTarget;
		PushConstants m_pushConstants;
	};
}
