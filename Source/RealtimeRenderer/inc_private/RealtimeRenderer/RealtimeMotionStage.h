#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;

	//writes the displacement of every pixel since the previous frame, right after the raster and only in frames in which a surface moved.
	//At the end of the frame it keeps the depth for the next one, and the visibility target for the Reprojection debug view. These copies
	//overwrite what the previous frame left there, so everything that reads that has to be connected in front of them
	class RealtimeMotionStage final : public RenderStage
	{
	public:

		enum RealtimeMotionStageConnection
		{
			REALTIMEMOTION_STAGE_CONNECTION_DISPLACEMENT, //output, only for loadDisplacement in realtime/reprojection.hlsl
			REALTIMEMOTION_STAGE_CONNECTION_DEPTH, //input
			REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY, //input
			REALTIMEMOTION_STAGE_CONNECTION_DEPTH_HISTORY, //input, from the last reader of the previous frame's depth
			REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY_HISTORY //input, from the last reader of the previous frame's visibility
		};

		RealtimeMotionStage(RealtimeSceneResources* sceneResources);
		~RealtimeMotionStage();

		//after update: the previous frame's visibility was kept, and its instance indices and triangles mean the same as this frame's
		bool isVisibilityHistoryValid() const { return m_visibilityHistoryValid; }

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

		static constexpr uint32_t CopyCount = 2; //depth, visibility

		//what the numbers in a visibility target depend on
		struct VisibilityVersions
		{
			uint64_t layout;
			uint64_t meshes;

			bool operator==(const VisibilityVersions& o) const { return layout == o.layout && meshes == o.meshes; }
		};

		bool isReprojectionView() const;
		void createMotionNode();
		void createCopyNodes();
		void updateVisibilityHistory();
		void executeMotion(const RenderGraphNodeExecutionContext& execContext);
		void executeCopy(uint32_t copyIndex, const RenderGraphNodeExecutionContext& execContext);
		void dispatchForAllPixels(PostProcessComputePassUtility& pass, const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		PostProcessComputePassUtility m_motionPass;
		ComputeNode* m_motionNode;
		PostProcessComputePassUtility m_copyPasses[CopyCount];
		ComputeNode* m_copyNodes[CopyCount];
		TextureHandle m_histories[CopyCount];
		OptionsVarHandle m_debugViewVar;
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;

		bool m_keepsVisibility; //the visibility history has a single pixel otherwise
		bool m_visibilityHistoryValid;
		uint64_t m_lastVisibilityFrame;
		VisibilityVersions m_lastVisibilityVersions;
	};
}
