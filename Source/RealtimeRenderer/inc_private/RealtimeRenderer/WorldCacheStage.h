#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/PrefixSumUtility.h>
#include <Gfx/RenderGraph/ComputeNode.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;
	class RealtimeGIData;

	//The world cache of global illumination, see realtime/gi/worldCache.hlsl. Shaders ask for the cells they need, and these are updated:
	//prepare: starts the frame. Then follow the passes of other stages that ask for cells of this frame.
	//request: sorts the cells that were asked for into buckets by priority.
	//grant: takes the first Realtime.GI.Cache.UpdateBudget of them.
	//update: traces a few rays per granted cell.
	//Then follow the passes of other stages that read the cache. What they ask for is updated in the next frame.
	//free: removes cells that nobody asked for in a while.
	//The buffers only exist in modes that use the cache
	class WorldCacheStage final : public RenderStage
	{
	public:

		enum CacheBuffer
		{
			CACHE_BUFFER_KEYS,
			CACHE_BUFFER_REQUEST_FRAMES,
			CACHE_BUFFER_CELLS,
			CACHE_BUFFER_STATE,
			CACHE_BUFFER_REQUESTS,
			CACHE_BUFFER_COUNT
		};

		enum WorldCacheStageConnection
		{
			WORLDCACHE_STAGE_CONNECTION_ENVIRONMENT, //input, see GIEnvironmentStage
			//+ CacheBuffer. The cache goes through every pass that asks for cells, and comes back from the last one, before and after its update
			WORLDCACHE_STAGE_CONNECTION_PREPARED,
			WORLDCACHE_STAGE_CONNECTION_UPDATE_REQUESTED = WORLDCACHE_STAGE_CONNECTION_PREPARED + CACHE_BUFFER_COUNT, //input
			WORLDCACHE_STAGE_CONNECTION_UPDATED = WORLDCACHE_STAGE_CONNECTION_UPDATE_REQUESTED + CACHE_BUFFER_COUNT,
			WORLDCACHE_STAGE_CONNECTION_REQUESTED = WORLDCACHE_STAGE_CONNECTION_UPDATED + CACHE_BUFFER_COUNT, //input
			WORLDCACHE_STAGE_CONNECTION_FINISHED = WORLDCACHE_STAGE_CONNECTION_REQUESTED + CACHE_BUFFER_COUNT
		};

		WorldCacheStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, RealtimeGIData* giData);
		~WorldCacheStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual bool needsRecompile() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override;
		virtual void afterSubmit() override;

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		static RenderGraphBufferSlotDefinition getBufferSlotDefinition();
		static BufferViewHandle getBufferView(GfxApiHandle gfx, CacheBuffer type, BufferHandle buffer);

	private:

		void destroyBuffers();
		void updateDescriptors(TopLevelAccelerationStructureHandle scene);
		void updateStats();
		void logStats();

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		RealtimeGIData* m_giData;

		PostProcessComputePassUtility m_clearPass;
		PostProcessComputePassUtility m_preparePass;
		PostProcessComputePassUtility m_countPass;
		PostProcessComputePassUtility m_requestPass;
		PrefixSumUtility m_bucketSums;
		PostProcessComputePassUtility m_grantPass;
		PostProcessComputePassUtility m_updatePass;
		PostProcessComputePassUtility m_freePass;
		ComputeNode* m_prepareNode;
		ComputeNode* m_countNode;
		ComputeNode* m_requestNode;
		ComputeNode* m_grantNode;
		ComputeNode* m_updateNode;
		ComputeNode* m_freeNode;

		BufferHandle m_buffers[CACHE_BUFFER_COUNT];
		BufferHandle m_requestArguments;
		BufferHandle m_grantedRequests;
		BufferHandle m_updateArguments;
		bool m_hasCells;
		bool m_needsClear;
		//this frame
		bool m_runs;
		bool m_clears;

		OptionsVarHandle m_logStatsVar;
		BufferHandle m_statsReadback;
		FenceHandle m_statsFence;
		uint64_t m_lastStatsFrame;
		uint32_t m_lastLoggedFrame;
	};
}
