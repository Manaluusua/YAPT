#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Gfx/RenderGraph/ComputeNode.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;
	class ShadowViewManager;

	//projects the view's depth into the shadow views of the shadow casting lights in each receiver's froxel (RealtimeLightGridStage):
	//every tile a receiver lands in requests the resolution level the receiver's pixel footprint needs (the finest one wins), then
	//marks the pages it touches at that level, or at the finer level the tile is already backed at. The tile requests
	//(SHADOW_TILE_REQUEST_SIZE_IN_BYTES per slot of the tile table) are cleared every frame
	class ShadowRequestStage final : public RenderStage
	{
	public:

		enum ShadowRequestStageConnection
		{
			SHADOWREQUEST_STAGE_CONNECTION_TILE_REQUESTS,
			SHADOWREQUEST_STAGE_CONNECTION_DEPTH, //input, the view's final depth
			SHADOWREQUEST_STAGE_CONNECTION_VISIBLE_LIGHTS, //input, CullingStage visible list over the light cull entries
			SHADOWREQUEST_STAGE_CONNECTION_LIGHT_GRID, //input, RealtimeLightGridStage
			//input and output: the tile headers as the previous frame left them come from ShadowAtlasStage (through ShadowPoseStage), are read here and go back to it
			SHADOWREQUEST_STAGE_CONNECTION_TILE_HEADERS,
			SHADOWREQUEST_STAGE_CONNECTION_ALLOC_STATE, //input and output the same way, for the bias of the requested levels
			SHADOWREQUEST_STAGE_CONNECTION_SHADOW_VIEWS, //input, ShadowPoseStage
			SHADOWREQUEST_STAGE_CONNECTION_POSE_STATES //input, ShadowPoseStage
		};

		ShadowRequestStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, ShadowViewManager* shadowViews);
		~ShadowRequestStage();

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

		//keep in sync with shadowMarkRequests.comp
		struct PushConstants
		{
			float texelScale;
			uint32_t lightCount;
			uint32_t tileCount;
			uint32_t pad;
		};

		enum MarkSlots
		{
			MARK_SLOT_TILE_REQUESTS,
			MARK_SLOT_DEPTH,
			MARK_SLOT_VISIBLE_LIGHTS,
			MARK_SLOT_LIGHT_GRID,
			MARK_SLOT_ALLOC_STATE,
			MARK_SLOT_SHADOW_VIEWS,
			MARK_SLOT_POSE_STATES,
			MARK_SLOT_TILE_HEADERS //mark pages only
		};

		void executeClear(const RenderGraphNodeExecutionContext& execContext);
		void executeMark(PostProcessComputePassUtility& pass, const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		ShadowViewManager* m_shadowViews;

		ComputeNode* m_clearNode;
		ComputeNode* m_markTilesNode;
		ComputeNode* m_markPagesNode;
		PostProcessComputePassUtility m_clearPass;
		PostProcessComputePassUtility m_markTilesPass;
		PostProcessComputePassUtility m_markPagesPass;
		BufferHandle m_tileRequests;
		PushConstants m_pushConstants;
		bool m_haveShadowViews;
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
	};
}
