#pragma once

#include <RealtimeRenderer/WorldCacheStage.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;
	class RealtimeGIData;

	//The probes of Realtime.GI.Mode PROBES, see realtime/gi/screenProbes.hlsl. The screen is divided into tiles of Realtime.GI.Probes.Spacing
	//pixels, and the probe of a tile lies on the surface in its middle. A quarter of them is updated per frame:
	//trace: sends the rays, and asks for the cells of the world cache that they hit. The cache updates them before the next pass.
	//resolve: adds the light of the rays to the averages of the probes.
	//filter: mixes neighbours while the probes have few updates.
	//list: chooses a probe per tile and for blocks of up to 8x8 tiles, for pixels.
	//All probes start again whenever something changes
	class ScreenProbeStage final : public RenderStage
	{
	public:

		enum ProbeBuffer
		{
			PROBE_BUFFER_PROBES,
			PROBE_BUFFER_LIGHT, //averages, only for this stage
			PROBE_BUFFER_PIXEL_LIGHT,
			PROBE_BUFFER_LISTS,
			PROBE_BUFFER_RECORDS, //only for this stage
			PROBE_BUFFER_COUNT
		};

		enum ScreenProbeStageConnection
		{
			SCREENPROBE_STAGE_CONNECTION_PROBES, //output
			SCREENPROBE_STAGE_CONNECTION_PIXEL_LIGHT, //output
			SCREENPROBE_STAGE_CONNECTION_LISTS, //output
			SCREENPROBE_STAGE_CONNECTION_VISIBILITY, //input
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

		void updateDescriptors(TopLevelAccelerationStructureHandle scene);
		void trace(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		RealtimeGIData* m_giData;

		PostProcessComputePassUtility m_tracePass;
		PostProcessComputePassUtility m_resolvePass;
		PostProcessComputePassUtility m_filterPass;
		PostProcessComputePassUtility m_listPass;
		ComputeNode* m_traceNode;
		ComputeNode* m_resolveNode;
		ComputeNode* m_filterNode;
		ComputeNode* m_listNode;

		BufferHandle m_buffers[PROBE_BUFFER_COUNT];
		//0 without probes
		uint32_t m_spacing;
		//of 2x2 tiles, one of them is updated per frame
		uint32_t m_blocksX;
		uint32_t m_blocksY;
		uint32_t m_listEntryCount;
		bool m_startsAgain;
		//this frame
		bool m_runs;
	};
}
