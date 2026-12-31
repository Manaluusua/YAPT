#pragma once

#include <RealtimeRenderer/ScreenProbeStage.h>

namespace YAPT
{
	//The indirect light of every pixel. Realtime.GI.Mode CACHE: the light of the cell of the world cache it lies in. PROBES: a mix of the screen
	//probes around it, averaged with the light that the same surface had in the last frames. Two textures swap roles every time the pass runs
	class GIPixelStage final : public RenderStage
	{
	public:

		enum GIPixelStageConnection
		{
			GIPIXEL_STAGE_CONNECTION_LIGHT, //output, light value per pixel. A single pixel in other modes, like the direction
			GIPIXEL_STAGE_CONNECTION_DIRECTION, //output, see packGIDirection
			GIPIXEL_STAGE_CONNECTION_VISIBILITY, //input
			GIPIXEL_STAGE_CONNECTION_SURFACES, //input, REALTIMESURFACE_STAGE_CONNECTION_CURRENT
			GIPIXEL_STAGE_CONNECTION_PROBES, //input, SCREENPROBE_STAGE_CONNECTION_*
			GIPIXEL_STAGE_CONNECTION_PROBE_LIGHT, //input
			GIPIXEL_STAGE_CONNECTION_PROBE_LISTS, //input
			GIPIXEL_STAGE_CONNECTION_DEPTH, //input
			GIPIXEL_STAGE_CONNECTION_PREVIOUS_SURFACES, //input, REALTIMESURFACE_STAGE_CONNECTION_PREVIOUS
			GIPIXEL_STAGE_CONNECTION_DISPLACEMENT, //input
			GIPIXEL_STAGE_CONNECTION_CACHE, //input, + WorldCacheStage::CacheBuffer
			GIPIXEL_STAGE_CONNECTION_REQUESTED_CACHE = GIPIXEL_STAGE_CONNECTION_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT //output, + WorldCacheStage::CacheBuffer
		};

		GIPixelStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData);
		~GIPixelStage();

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

	private:

		void bindTextures();
		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeGIData* m_giData;
		PostProcessComputePassUtility m_cellsPass;
		PostProcessComputePassUtility m_probesPass;
		ComputeNode* m_node;
		TextureHandle m_lightTextures[2];
		uint32_t m_currentLight; //index in m_lightTextures
		bool m_hasFullTextures;
		//the light of the last frame is that of the last image
		bool m_isLightValid;
		//this frame
		bool m_runs;
		bool m_hasHistory;
		uint32_t m_lastMode;
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
	};
}
