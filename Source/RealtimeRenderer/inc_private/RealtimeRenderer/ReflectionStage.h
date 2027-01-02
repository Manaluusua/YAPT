#pragma once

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

	//Rays from reflecting surfaces through the visible ones. Every pixel takes the light of the rays around it that fit to its surface, which is added to the
	//lit color. Rays that find nothing bring the indirect light of their surface. Without Realtime.Reflections.ScreenTrace nothing is recorded, and the
	//textures have a single pixel
	class ReflectionStage final : public RenderStage
	{
	public:

		enum ReflectionStageConnection
		{
			REFLECTION_STAGE_CONNECTION_COLOR, //output, the lit color with the reflections
			REFLECTION_STAGE_CONNECTION_REFLECTION, //output, for the debug views
			REFLECTION_STAGE_CONNECTION_RAY_LIGHT, //output, for the debug views
			REFLECTION_STAGE_CONNECTION_LIT_COLOR, //input, the reflections are drawn into the same texture
			REFLECTION_STAGE_CONNECTION_DEPTH, //input
			REFLECTION_STAGE_CONNECTION_SHADING_INFO, //input
			REFLECTION_STAGE_CONNECTION_SURFACES, //input, RealtimeSurfaceStage
			REFLECTION_STAGE_CONNECTION_GI_LIGHT, //input
			REFLECTION_STAGE_CONNECTION_GI_DIRECTION //input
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
		virtual void beforeExecute(const ExecuteData& data) override {};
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
		};

		//keep in sync with realtime/reflections/reflectResolve.comp
		struct ResolvePushConstants
		{
			float maxRoughness;
			uint32_t raySpacing;
			uint32_t reusesRays;
		};

		//keep in sync with realtime/reflections/reflectAdd.frag
		struct AddPushConstants
		{
			float maxRoughness;
		};

		bool isEnabled() const;
		uint32_t calculatePyramidMipCount() const;
		uint32_t calculateRaySpacing() const;
		void createDepthNode();
		void createTraceNode();
		void createResolveNode();
		void createAddNode();
		void updateTracePass();
		void updateResolvePass();
		void executeTrace(const RenderGraphNodeExecutionContext& execContext);
		void executeResolve(const RenderGraphNodeExecutionContext& execContext);
		void executeAdd(const RenderGraphNodeExecutionContext& execContext);
		void updateStats();
		void logStats();

		RealtimeSceneResources* m_sceneResources;
		RealtimeGIData* m_giData;
		DepthPyramidBuilder m_pyramidBuilder;
		PostProcessComputePassUtility m_tracePass;
		PostProcessComputePassUtility m_resolvePass;
		PostProcessGraphicsPassUtility m_addPass;
		ComputeNode* m_depthNode;
		ComputeNode* m_traceNode;
		ComputeNode* m_resolveNode;
		RenderNode* m_addNode;
		TextureHandle m_pyramid;
		BufferHandle m_pyramidCounter;
		uint32_t m_pyramidMipCount;
		bool m_hasFullTextures;
		uint32_t m_raySpacing; //pixels per ray along x and y
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
		TracePushConstants m_tracePushConstants;
		ResolvePushConstants m_resolvePushConstants;

		OptionsVarHandle m_screenTraceVar;
		OptionsVarHandle m_resolutionVar;
		FloatVarHandle m_maxRoughnessVar;
		FloatVarHandle m_thicknessVar;
		OptionsVarHandle m_logStatsVar;
		OptionsVarHandle m_reuseRaysVar;
		IntVarHandle m_renderResolutionVar;

		BufferHandle m_statsBuffer;
		BufferHandle m_statsReadback;
		FenceHandle m_statsFence;
		uint64_t m_lastStatsFrame;
		uint32_t m_lastStats[REFLECTION_STATS_COUNTERS]; //the counters are never reset
	};
}
