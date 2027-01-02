#pragma once

#include <RealtimeRenderer/WorldCacheStage.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/DepthPyramidBuilder.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Math/Math.h>
#include <realtime/reflections/reflectionTypes.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeGIData;

	//Rays from reflecting surfaces through the visible ones. The ones that find nothing there are ray traced, or bring the indirect light of their
	//surface without Realtime.Reflections.RayTracing. Every pixel takes the light of the rays around it that fit to its surface and averages it with
	//the light of the last frames, and the result is added to the lit color. When RealtimeGIData::isRunning returns false only the last result is
	//added. Without reflections nothing is recorded, and the textures have a single pixel
	class ReflectionStage final : public RenderStage
	{
	public:

		enum ReflectionStageConnection
		{
			REFLECTION_STAGE_CONNECTION_COLOR, //output, the lit color with the reflections
			REFLECTION_STAGE_CONNECTION_REFLECTION, //output, for the debug views
			REFLECTION_STAGE_CONNECTION_RAY_LIGHT, //output, for the debug views
			REFLECTION_STAGE_CONNECTION_HISTORY_VIEW, //output, a single pixel if it isn't selected
			REFLECTION_STAGE_CONNECTION_LIT_COLOR, //input, the reflections are drawn into the same texture
			REFLECTION_STAGE_CONNECTION_DEPTH, //input
			REFLECTION_STAGE_CONNECTION_SHADING_INFO, //input
			REFLECTION_STAGE_CONNECTION_SURFACES, //input, RealtimeSurfaceStage
			REFLECTION_STAGE_CONNECTION_PREVIOUS_SURFACES, //input, RealtimeSurfaceStage
			REFLECTION_STAGE_CONNECTION_DISPLACEMENT, //input, RealtimeMotionStage
			REFLECTION_STAGE_CONNECTION_GI_LIGHT, //input
			REFLECTION_STAGE_CONNECTION_GI_DIRECTION, //input
			REFLECTION_STAGE_CONNECTION_VISIBILITY, //input
			REFLECTION_STAGE_CONNECTION_ENVIRONMENT, //input, GIENVIRONMENT_STAGE_CONNECTION_AVERAGE
			REFLECTION_STAGE_CONNECTION_FINE_ENVIRONMENT, //input, GIENVIRONMENT_STAGE_CONNECTION_FINE
			REFLECTION_STAGE_CONNECTION_CACHE, //input, + WorldCacheStage::CacheBuffer
			REFLECTION_STAGE_CONNECTION_REQUESTED_CACHE = REFLECTION_STAGE_CONNECTION_CACHE + WorldCacheStage::CACHE_BUFFER_COUNT //output, + WorldCacheStage::CacheBuffer
		};

		ReflectionStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData);
		~ReflectionStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual bool needsRecompile() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override;
		virtual void afterSubmit() override;

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		//keep in sync with realtime/reflections/reflectScreen.comp
		struct TracePushConstants
		{
			float maxRoughness;
			float thickness;
			uint32_t raySpacing;
			uint32_t countsStats;
			uint32_t tracesScreen;
			uint32_t tracesRays;
		};

		//keep in sync with realtime/reflections/reflectRays.comp
		struct RaysPushConstants
		{
			float maxRoughness;
			uint32_t raySpacing;
			uint32_t countsStats;
		};

		//keep in sync with realtime/reflections/reflectResolve.comp
		struct ResolvePushConstants
		{
			float maxRoughness;
			uint32_t raySpacing;
			uint32_t reusesRays;
		};

		//keep in sync with realtime/reflections/reflectAverage.comp
		struct AveragePushConstants
		{
			uint32_t history;
			uint32_t drawsView;
		};

		//keep in sync with realtime/reflections/reflectAdd.frag
		struct AddPushConstants
		{
			float maxRoughness;
		};

		bool isEnabled() const;
		bool isHistoryViewSelected() const;
		uint32_t calculatePyramidMipCount() const;
		uint32_t calculateRaySpacing() const;
		void createDepthNode();
		void createTraceNode();
		void createRayNodes();
		void createResolveNode();
		void createAverageNode();
		void createAddNode();
		void bindAverages();
		void updateTracePass();
		void updateRayPasses(TopLevelAccelerationStructureHandle scene);
		void updateResolvePass();
		void updateAveragePass();
		void dispatch(PostProcessComputePassUtility& pass, const void* pushConstants, uint32_t sizeInBytes, uint32_t pixelsPerThread, const RenderGraphNodeExecutionContext& execContext);
		void executeRays(const RenderGraphNodeExecutionContext& execContext);
		void executeAdd(const RenderGraphNodeExecutionContext& execContext);
		void updateStats();
		void logStats();

		RealtimeSceneResources* m_sceneResources;
		RealtimeGIData* m_giData;
		DepthPyramidBuilder m_pyramidBuilder;
		PostProcessComputePassUtility m_tracePass;
		PostProcessComputePassUtility m_countPass;
		PostProcessComputePassUtility m_raysPass;
		PostProcessComputePassUtility m_resolvePass;
		PostProcessComputePassUtility m_averagePass;
		PostProcessGraphicsPassUtility m_addPass;
		ComputeNode* m_depthNode;
		ComputeNode* m_traceNode;
		ComputeNode* m_countNode;
		ComputeNode* m_raysNode;
		ComputeNode* m_resolveNode;
		ComputeNode* m_averageNode;
		RenderNode* m_addNode;
		TextureHandle m_pyramid;
		BufferHandle m_pyramidCounter;
		uint32_t m_pyramidMipCount;
		BufferHandle m_rayList; //blocks of the rays that are ray traced
		BufferHandle m_rayCounts;
		BufferHandle m_rayArguments;
		//light and history, they swap roles in every frame in which the passes run
		TextureHandle m_averages[2][2];
		uint32_t m_currentAverage;
		bool m_isAverageValid;
		bool m_hasFullTextures;
		bool m_hasHistoryView;
		bool m_hasRayList;
		bool m_runs; //in this frame. Otherwise only the last average is added
		bool m_tracesRays; //in this frame, for the ones that the screen can't answer
		uint32_t m_raySpacing; //pixels per ray along x and y
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
		TracePushConstants m_tracePushConstants;
		RaysPushConstants m_raysPushConstants;
		ResolvePushConstants m_resolvePushConstants;
		AveragePushConstants m_averagePushConstants;

		OptionsVarHandle m_resolutionVar;
		FloatVarHandle m_maxRoughnessVar;
		FloatVarHandle m_thicknessVar;
		OptionsVarHandle m_logStatsVar;
		OptionsVarHandle m_reuseRaysVar;
		OptionsVarHandle m_historyVar;
		IntVarHandle m_renderResolutionVar;

		BufferHandle m_statsBuffer;
		BufferHandle m_statsReadback;
		FenceHandle m_statsFence;
		uint64_t m_lastStatsFrame;
		uint32_t m_lastStats[REFLECTION_STATS_COUNTERS]; //the counters are never reset
	};
}
