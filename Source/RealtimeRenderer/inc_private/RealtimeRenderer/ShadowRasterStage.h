#pragma once

#include <Common/Vector.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/GrowableGraphBuffer.h>
#include <Renderer/Shared/Utility/PipelineLayoutHelper.h>
#include <Renderer/Shared/Utility/PipelineStateDescriptionUtility.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <realtime/shadowTypes.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class ShadowViewManager;
	class ShadowAtlasStage;

	//renders the pages ShadowAtlasStage hands out this frame (its render list) into the pool slices, see realtime/shadowRaster.comp:
	//view work: per view the rect of grid tiles with pages to render. Caster culling: per (instance, view) the shadow casting
	//instances that reach it, as meshlet chunks. Draw building: per meshlet one indirect draw per page it reaches, in regions by
	//slice and bias kind. Then a depth-only render node per slice clears the slice's new pages and draws its two regions, each
	//draw offset into its page and clipped to it (realtime/shadowRaster.vertex)
	class ShadowRasterStage final : public RenderStage
	{
	public:

		enum ShadowRasterStageConnection
		{
			SHADOWRASTER_STAGE_CONNECTION_TILE_HEADERS, //input, ShadowAtlasStage
			SHADOWRASTER_STAGE_CONNECTION_PAGE_TABLES, //input
			SHADOWRASTER_STAGE_CONNECTION_RENDER_LIST, //input
			SHADOWRASTER_STAGE_CONNECTION_TILE_RENDER_MASKS, //input
			SHADOWRASTER_STAGE_CONNECTION_SHADOW_VIEWS, //input, ShadowPoseStage
			SHADOWRASTER_STAGE_CONNECTION_SLICE_0 //output, + slice index: the pool slice with this frame's pages rendered
		};

		ShadowRasterStage(RealtimeSceneResources* sceneResources, ShadowViewManager* shadowViews, const ShadowAtlasStage* shadowAtlas);
		~ShadowRasterStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};
		virtual void afterSubmit() override;

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		//keep in sync with shadowRaster.comp
		struct CullPushConstants
		{
			uint32_t viewCount;
			uint32_t instanceCount;
			uint32_t chunkCapacity;
			uint32_t regionCapacity;
		};

		//keep in sync with shadowRaster.vertex and shadowClearPages.vertex
		struct DrawPushConstants
		{
			float constantBias;
			uint32_t slice;
			uint32_t pad[2];
		};

		enum Pso
		{
			PSO_CLEAR,
			PSO_DIRECTIONAL,
			PSO_PERSPECTIVE,
			PSO_COUNT
		};

		struct NeededReadback
		{
			BufferHandle buffer = YAPT_NULL_HANDLE;
			FenceHandle fence = InvalidFenceHandle;
		};

		void executeViewWork(const RenderGraphNodeExecutionContext& execContext);
		void executeCull(const RenderGraphNodeExecutionContext& execContext);
		void executeBuild(const RenderGraphNodeExecutionContext& execContext);
		void executeSlice(uint32_t slice, const RenderGraphNodeExecutionContext& execContext);
		void recreatePsos();
		void destroyPsos();
		void readBackNeeded();
		void growToNeeded(const uint32_t* needed);

		RealtimeSceneResources* m_sceneResources;
		ShadowViewManager* m_shadowViews;
		const ShadowAtlasStage* m_atlas;

		ComputeNode* m_viewWorkNode;
		ComputeNode* m_cullNode;
		ComputeNode* m_buildNode;
		RenderNode* m_sliceNodes[SHADOW_MAX_POOL_SLICES];
		uint32_t m_sliceNodeCount;

		PostProcessComputePassUtility m_viewWorkPass;
		PostProcessComputePassUtility m_cullPass;
		PostProcessComputePassUtility m_buildPass;

		PipelineLayoutHelper m_clearLayout;
		PipelineLayoutHelper m_drawLayout;
		GraphicsPipelineStateDescHelper m_clearPsoDesc;
		GraphicsPipelineStateDescHelper m_drawPsoDesc;
		GraphicsPipelineStateHandle m_psos[PSO_COUNT];
		uint64_t m_psoRenderPassSignature;
		float m_psoSlopeBias[SHADOW_BIAS_KINDS];
		DescriptorSetHandle m_clearDescSet;
		DescriptorSetHandle m_drawDescSet;

		GrowableGraphBuffer m_viewRects;
		GrowableGraphBuffer m_chunks;
		GrowableGraphBuffer m_drawArgs;
		GrowableGraphBuffer m_drawRecords;
		BufferHandle m_buildArgs;
		BufferHandle m_drawState;

		uint32_t m_regionCapacity;
		uint32_t m_chunkCapacity;
		CullPushConstants m_cullPushConstants;
		DrawPushConstants m_drawPushConstants;

		FloatVarHandle m_constantBiasVar;
		FloatVarHandle m_directionalSlopeBiasVar;
		FloatVarHandle m_localSlopeBiasVar;

		Vector<NeededReadback> m_neededReadbacks; //ring, one more than there are frames in flight
		size_t m_nextNeededReadback;
	};
}
