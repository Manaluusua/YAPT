#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/PrefixSumUtility.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <realtime/shadowTypes.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class ShadowViewManager;

	//the shadow page pool and the persistent tile state: tile headers, active and pending page tables, physical page metadata, the
	//free list and the allocation state. Every frame, on the GPU, after ShadowRequestStage:
	//prepare: per tile, releases backing that now shows something else or that a full pool needs elsewhere, swaps a pending finer
	//level in once every page it needs is rendered, and picks the level the tile builds.
	//invalidate: marks the pages under the boxes RealtimeSceneResources reports changed dirty.
	//classify: per tile, the new pages it needs and the dirty pages whose turn it is (Realtime.Shadows.Stagger), counted into
	//priority buckets: what has nothing to sample yet first, the rest by the nearest receiver's distance and the time it waited.
	//allocate: in bucket order, as many as Realtime.Shadows.PageUpdateBudget and the free pages allow go to the render list and
	//count as rendered this frame, the rest has to wait.
	//The pool starts with one slice of SHADOW_POOL_SLICE_PAGES pages and grows a slice at a time, up to
	//Realtime.Shadows.MaxPoolSlices, when the read back stats show failed allocations. Every slice is its own depth texture, so
	//growing keeps what the others hold; a change of the slice count recompiles the graph (ShadowRasterStage has a node per slice).
	//When a pool that cannot grow is too small for what is visible, the levels ShadowRequestStage requests are biased until it fits
	class ShadowAtlasStage final : public RenderStage
	{
	public:

		enum ShadowAtlasStageConnection
		{
			SHADOWATLAS_STAGE_CONNECTION_TILE_REQUESTS, //input, ShadowRequestStage
			//output, the tile headers as the previous frame left them (after this frame's pool maintenance): they go through
			//ShadowPoseStage and ShadowRequestStage first and come back through TILE_HEADERS_FROM_REQUESTS
			SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS_TO_REQUESTS,
			SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS_FROM_REQUESTS, //input
			//the allocation state takes the same way, for its level bias
			SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE_TO_REQUESTS,
			SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE_FROM_REQUESTS, //input
			SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS, //after the allocation, ShadowPoseStage finishes them
			SHADOWATLAS_STAGE_CONNECTION_TILE_SCRATCH,
			SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE, //after the allocation
			SHADOWATLAS_STAGE_CONNECTION_SHADOW_VIEWS, //input, ShadowPoseStage
			SHADOWATLAS_STAGE_CONNECTION_PAGE_TABLES,
			SHADOWATLAS_STAGE_CONNECTION_PAGE_META,
			SHADOWATLAS_STAGE_CONNECTION_RENDER_LIST,
			SHADOWATLAS_STAGE_CONNECTION_TILE_RENDER_MASKS //the pages each tile renders this frame
		};

		ShadowAtlasStage(RealtimeSceneResources* sceneResources, ShadowViewManager* shadowViews);
		~ShadowAtlasStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual bool needsRecompile() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};
		virtual void afterSubmit() override;

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		//pages of the slices the pool has this frame
		uint32_t getPoolPageCount() const { return m_sliceCount * SHADOW_POOL_SLICE_PAGES; }
		uint32_t getSliceCount() const { return m_sliceCount; }
		TextureHandle getSliceTexture(uint32_t slice) const { return m_sliceTextures[slice]; }

	private:

		//keep in sync with shadowAllocate.comp
		struct PushConstants
		{
			uint32_t frameIndex;
			uint32_t poolPageCount;
			uint32_t retentionFrames;
			uint32_t growFirstPage;
			uint32_t growCount;
			uint32_t canGrow;
			uint32_t pageBudget;
			float staggerDistance;
			uint32_t staggerMaxDelay;
			uint32_t pad[3];
		};

		//keep in sync with shadowInvalidate.comp
		struct InvalidatePushConstants
		{
			uint32_t invalidationCount;
			uint32_t viewCount;
			uint32_t pad[2];
		};

		enum PersistentBuffer
		{
			PERSISTENT_TILE_HEADERS,
			PERSISTENT_PAGE_TABLES,
			PERSISTENT_PAGE_META,
			PERSISTENT_FREE_STACK,
			PERSISTENT_ALLOC_STATE,
			PERSISTENT_COUNT
		};

		void executeMaintenance(const RenderGraphNodeExecutionContext& execContext);
		void executeInvalidate(const RenderGraphNodeExecutionContext& execContext);
		void executePerTile(PostProcessComputePassUtility& pass, const RenderGraphNodeExecutionContext& execContext);
		void executeFinalize(const RenderGraphNodeExecutionContext& execContext);
		uint32_t getMaxSliceCount() const;
		void updateStats();
		void createSliceTexture(uint32_t slice);

		ComputeNode* m_maintenanceNode;
		ComputeNode* m_prepareNode;
		ComputeNode* m_classifyNode;
		ComputeNode* m_invalidateNode;
		ComputeNode* m_allocateNode;
		ComputeNode* m_finalizeNode;
		PostProcessComputePassUtility m_initPass;
		PostProcessComputePassUtility m_growPass;
		PostProcessComputePassUtility m_preparePass;
		PostProcessComputePassUtility m_classifyPass;
		PrefixSumUtility m_bucketSums;
		PostProcessComputePassUtility m_allocatePass;
		PostProcessComputePassUtility m_finalizePass;
		PostProcessComputePassUtility m_invalidatePass;
		InvalidatePushConstants m_invalidatePushConstants;
		RealtimeSceneResources* m_sceneResources;
		ShadowViewManager* m_shadowViews;

		BufferHandle m_persistent[PERSISTENT_COUNT];
		BufferHandle m_tileScratch;
		BufferHandle m_renderList;
		BufferHandle m_renderMasks;
		TextureHandle m_sliceTextures[SHADOW_MAX_POOL_SLICES];

		PushConstants m_pushConstants;
		uint32_t m_sliceCount;
		uint32_t m_compiledSliceCount;
		bool m_needsInit;
		//this frame's maintenance: init or grow
		bool m_initThisFrame;
		bool m_growThisFrame;
		bool m_growRequested;
		//a slice was added, its pages join the free list in the next update
		bool m_growPending;

		IntVarHandle m_maxSlicesVar;
		IntVarHandle m_retentionVar;
		IntVarHandle m_pageBudgetVar;
		OptionsVarHandle m_staggerEnableVar;
		FloatVarHandle m_staggerDistanceVar;
		IntVarHandle m_staggerMaxDelayVar;
		OptionsVarHandle m_logStatsVar;

		BufferHandle m_statsReadback;
		FenceHandle m_statsFence;
		uint64_t m_lastStatsFrame;
	};
}
