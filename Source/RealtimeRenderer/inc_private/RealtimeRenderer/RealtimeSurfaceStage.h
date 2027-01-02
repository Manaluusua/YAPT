#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeGIData;

	//writes the distance and the interpolated normal of every pixel, and keeps those of the previous frame: two textures swap roles every time
	//the pass runs. Read them with realtime/surfaceHistory.hlsl. The pass runs while something uses it. With global illumination alone it stops one
	//frame after that, when nothing has changed for a while: both textures show the same image then, which stays right until the next change
	class RealtimeSurfaceStage final : public RenderStage
	{
	public:

		enum RealtimeSurfaceStageConnection
		{
			REALTIMESURFACE_STAGE_CONNECTION_VISIBILITY, //input
			REALTIMESURFACE_STAGE_CONNECTION_DEPTH, //input
			REALTIMESURFACE_STAGE_CONNECTION_CURRENT, //output
			REALTIMESURFACE_STAGE_CONNECTION_PREVIOUS //output, for compute and fragment shaders. Only while RealtimeFrameHistory::hasPixelSurfaces
		};

		RealtimeSurfaceStage(RealtimeSceneResources* sceneResources, const RealtimeGIData* giData);
		~RealtimeSurfaceStage();

		//false: nothing uses the textures in this frame, and they have a single pixel. Known after prepare
		bool isUsed() const { return m_isUsed; }

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual bool needsRecompile() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override {};
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		//the Reprojection view or the reflections
		bool isNeededInEveryFrame() const;
		bool hasUsers() const;
		void bindTextures();
		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		const RealtimeGIData* m_giData;
		PostProcessComputePassUtility m_pass;
		ComputeNode* m_node;
		TextureHandle m_textures[2];
		uint32_t m_current; //index in m_textures
		OptionsVarHandle m_debugViewVar;
		OptionsVarHandle m_screenTraceVar;
		bool m_isUsed;
		bool m_running;
		bool m_giRan; //in the previous frame
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
	};
}
