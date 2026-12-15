#pragma once

#include <Math/Math.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <realtime/shadowTypes.h>

namespace YAPT
{
	class ShadowViewManager;

	//Which pose of every shadow casting light is rendered and which one is sampled. When a light changes, its new pose goes into the
	//second half of its view and tile slots, and the previous pose keeps being sampled until every page the receivers need of the
	//new one is rendered. A light whose pages fit into the frame's page budget switches in the same frame, otherwise its shadow lags
	//behind but never has holes. On the GPU, as only there it is known in the same frame what got rendered, see realtime/shadowPoses.comp:
	//resolve, before ShadowRequestStage: writes the frame's views and pose states, starts a light's new pose unless one is already
	//being rendered, and keeps the pages of the pose that is sampled.
	//commit, after ShadowAtlasStage's allocation: switches to the poses that are complete and gives the pages of the previous ones back
	class ShadowPoseStage final : public RenderStage
	{
	public:

		enum ShadowPoseStageConnection
		{
			SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_IN, //input, ShadowAtlasStage after its pool maintenance
			SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_TO_REQUESTS, //output
			SHADOWPOSE_STAGE_CONNECTION_VIEWS, //output, ShadowViewGPU per view slot
			SHADOWPOSE_STAGE_CONNECTION_POSE_STATES, //output, for the requests
			SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_ALLOCATED, //input, ShadowAtlasStage after its allocation
			SHADOWPOSE_STAGE_CONNECTION_TILE_SCRATCH, //input, ShadowAtlasStage
			SHADOWPOSE_STAGE_CONNECTION_ALLOC_STATE, //input, ShadowAtlasStage
			SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS, //output, the final ones
			SHADOWPOSE_STAGE_CONNECTION_POSE_STATES_COMMITTED //output, for sampling
		};

		ShadowPoseStage(ShadowViewManager* shadowViews);
		~ShadowPoseStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		//call before the pipeline's update every frame
		void setCameraPosition(const vec3& positionWS);

		//of the VIEWS connection's buffer
		static BufferViewHandle getViewsView(GfxApiHandle gfx, BufferHandle views);

	private:

		//keep in sync with shadowPoses.comp
		struct PushConstants
		{
			float cameraPositionWS[3];
			uint32_t frameIndex;
			uint32_t viewCount;
			uint32_t reset;
			uint32_t pad[2];
		};

		void execute(PostProcessComputePassUtility& pass, uint32_t groupCount, const RenderGraphNodeExecutionContext& execContext);

		ShadowViewManager* m_shadowViews;
		ComputeNode* m_resolveNode;
		ComputeNode* m_commitNode;
		PostProcessComputePassUtility m_resolvePass;
		PostProcessComputePassUtility m_commitPass;

		//persistent
		BufferHandle m_poses;
		BufferHandle m_poseStates;
		BufferHandle m_views;
		BufferHandle m_frameStates;

		PushConstants m_pushConstants;
		vec3 m_cameraPosition;
		bool m_needsReset;
	};
}
