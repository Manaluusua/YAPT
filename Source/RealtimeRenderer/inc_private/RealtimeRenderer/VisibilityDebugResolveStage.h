#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class CullingStage;
	class RealtimeMotionStage;

	//the realtime pipeline's output: the tonemapped lit image in the Lit view, otherwise colors the visibility target entries based
	//on instance id, primitive id and uv, or shows the depth / depth pyramid
	class VisibilityDebugResolveStage final : public RenderStage
	{
	public:

		enum VisibilityDebugResolveStageConnection
		{
			VISIBILITYRESOLVE_STAGE_CONNECTION_COLOR,
			VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY,
			VISIBILITYRESOLVE_STAGE_CONNECTION_DEPTH,
			VISIBILITYRESOLVE_STAGE_CONNECTION_DEPTH_PYRAMID,
			VISIBILITYRESOLVE_STAGE_CONNECTION_LIT_COLOR, //input, tonemapped
			VISIBILITYRESOLVE_STAGE_CONNECTION_LIT_COLOR_HDR, //input, before tonemapping
			VISIBILITYRESOLVE_STAGE_CONNECTION_DISPLACEMENT, //input
			VISIBILITYRESOLVE_STAGE_CONNECTION_GI_DEBUG_COLOR, //input, GIDebugViewStage
			VISIBILITYRESOLVE_STAGE_CONNECTION_PREVIOUS_SURFACES, //input, RealtimeSurfaceStage
			VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION, //input, ReflectionStage
			VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION_RAY_LIGHT, //input, ReflectionStage
			VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION_HISTORY_VIEW, //input, ReflectionStage
			VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY_HISTORY //output: where the previous frame's visibility was read, for the next node that uses the texture
		};

		//depthPyramidSource gives the mip count of the DEPTH_PYRAMID input
		VisibilityDebugResolveStage(RealtimeSceneResources* sceneResources, CullingStage* depthPyramidSource, const RealtimeMotionStage* motionStage);
		~VisibilityDebugResolveStage();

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

		//keep in sync with visibilityDebugResolve.frag
		struct PushConstants
		{
			uint32_t debugView;
			uint32_t pyramidMip;
			uint32_t visibilityHistoryIsValid;
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		CullingStage* m_depthPyramidSource;
		const RealtimeMotionStage* m_motionStage;
		PostProcessGraphicsPassUtility m_resolvePass;
		RenderNode* m_resolveNode;
		TextureHandle m_colorTarget;
	};
}
