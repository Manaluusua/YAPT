#pragma once

#include <RealtimeRenderer/WorldCacheStage.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;
	class RealtimeGIData;

	//The probes of Realtime.GI.Mode PROBES, see realtime/gi/screenProbes.hlsl. The screen is divided into tiles of Realtime.GI.Probes.Spacing
	//pixels, and every tile has a probe on a surface that it shows:
	//reproject: takes the probes of the previous frame along to the tiles where their surfaces are now. Only in frames in which that changed. It
	//copies them into a second set of buffers, and the sets swap.
	//request: tiles without a probe borrow the one of a neighbour, or ask for a new one. All others ask for an update.
	//count: finds out how many requests of each priority there are.
	//grant: takes the first Realtime.GI.Probes.UpdateBudget of them, and creates the new probes.
	//trace: sends the rays, and asks for the cells of the world cache that they hit. The cache updates them before the next pass.
	//resolve: adds the light of the rays to the averages of the probes.
	//filter: mixes neighbours while the probes have few updates.
	//list: chooses a probe per tile and for blocks of up to 8x8 tiles, for pixels
	class ScreenProbeStage final : public RenderStage
	{
	public:

		enum ProbeBuffer
		{
			//there are two of these, see m_sets
			PROBE_BUFFER_PROBES,
			PROBE_BUFFER_LIGHT, //averages, only for this stage
			PROBE_BUFFER_PIXEL_LIGHT,
			PROBE_BUFFERS_PER_SET,

			PROBE_BUFFER_LISTS = PROBE_BUFFERS_PER_SET,
			//only for this stage
			PROBE_BUFFER_RECORDS,
			PROBE_BUFFER_UPDATES,
			PROBE_BUFFER_ARGUMENTS,
			PROBE_BUFFER_REQUESTS,
			PROBE_BUFFER_COUNT
		};

		enum ScreenProbeStageConnection
		{
			SCREENPROBE_STAGE_CONNECTION_PROBES, //output
			SCREENPROBE_STAGE_CONNECTION_PIXEL_LIGHT, //output
			SCREENPROBE_STAGE_CONNECTION_LISTS, //output
			SCREENPROBE_STAGE_CONNECTION_REQUESTS, //output, for a debug view
			SCREENPROBE_STAGE_CONNECTION_VISIBILITY, //input
			SCREENPROBE_STAGE_CONNECTION_DEPTH, //input
			SCREENPROBE_STAGE_CONNECTION_SURFACES, //input, REALTIMESURFACE_STAGE_CONNECTION_CURRENT
			SCREENPROBE_STAGE_CONNECTION_DISPLACEMENT, //input
			SCREENPROBE_STAGE_CONNECTION_ENVIRONMENT, //input, see GIEnvironmentStage
			SCREENPROBE_STAGE_CONNECTION_UPDATED_CELLS, //input, WorldCacheStage::CACHE_BUFFER_CELLS after the update
			SCREENPROBE_STAGE_CONNECTION_READ_CELLS, //output, the same behind the resolve
			SCREENPROBE_STAGE_CONNECTION_CACHE, //input, + WorldCacheStage::CacheBuffer, before the update
			SCREENPROBE_STAGE_CONNECTION_REQUESTED_CACHE = SCREENPROBE_STAGE_CONNECTION_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT //output, + WorldCacheStage::CacheBuffer
		};

		ScreenProbeStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, RealtimeGIData* giData);
		~ScreenProbeStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual bool needsRecompile() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override {};
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override;

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		static BufferViewHandle getBufferView(GfxApiHandle gfx, ProbeBuffer type, BufferHandle buffer);

	private:

		void createNodesForPlacement();
		void createNodesForLight();
		void connectNodes();
		void bindSets();
		//probes that can be updated in a frame
		uint32_t getUpdateCapacity() const;
		//of the lists with blocks of up to this many tiles per side
		uint32_t countListEntries(uint32_t maxBlockTiles) const;
		void updateDescriptors(TopLevelAccelerationStructureHandle scene);
		void reproject(const RenderGraphNodeExecutionContext& execContext);
		//for the passes of probeRequests.comp
		void dispatchForRequests(PostProcessComputePassUtility& pass, const RenderGraphNodeExecutionContext& execContext, uint32_t groupsX, uint32_t groupsY);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		RealtimeGIData* m_giData;

		PostProcessComputePassUtility m_reprojectPass;
		PostProcessComputePassUtility m_requestPass;
		PostProcessComputePassUtility m_countPass;
		PostProcessComputePassUtility m_grantPass;
		PostProcessComputePassUtility m_tracePass;
		PostProcessComputePassUtility m_resolvePass;
		PostProcessComputePassUtility m_filterPass;
		PostProcessComputePassUtility m_listPass;
		ComputeNode* m_reprojectNode;
		ComputeNode* m_requestNode;
		ComputeNode* m_countNode;
		ComputeNode* m_grantNode;
		ComputeNode* m_traceNode;
		ComputeNode* m_resolveNode;
		ComputeNode* m_filterNode;
		ComputeNode* m_listNode;

		//probes, their light and their light for pixels, of this frame and of the one before the last reprojection
		BufferHandle m_sets[2][PROBE_BUFFERS_PER_SET];
		uint32_t m_currentSet;
		BufferHandle m_buffers[PROBE_BUFFER_COUNT]; //those of the sets are not used
		//0 without probes
		uint32_t m_spacing;
		//0: no limit
		uint32_t m_updateBudget;
		uint32_t m_tilesX;
		uint32_t m_tilesY;
		//the grant works on the tiles in a scattered order, see getScatteredTile in probeRequests.comp
		uint32_t m_grantGroups;
		uint32_t m_grantGroupFactor;
		//there are no probes that could be taken along
		bool m_startsAgain;
		//this frame
		bool m_runs;
		bool m_reprojects;
		bool m_clears;
	};
}
