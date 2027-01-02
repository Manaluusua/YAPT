#pragma once

#include <Math/Math.h>
#include <Common/JobScheduler.h>
#include <Common/Vector.h>
#include <RealtimeRenderer/RealtimeGIChanges.h>
#include <RealtimeRenderer/RealtimeLightTree.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	class CRenderer;
	class RenderResourcesPool;
	class RealtimeSceneResources;
	class RealtimeLightData;

	//keep in sync with realtime/gi/giResources.hlsl
	struct GIConstants
	{
		uint32_t mode;
		uint32_t unchangedFrames;
		uint32_t referencePaths;
		uint32_t referenceUsesAveragedEnvironment;
		uint32_t punctualLightCount;
		uint32_t directionalLightCount;
		uint32_t emitterCount;
		uint32_t environmentType;
		uint32_t environmentTexture;
		float environmentIntensity;
		float ambient;
		uint32_t frame;
		uint32_t randomSeed;
		float cacheCellScale;
		uint32_t cacheUpdateBudget;
		uint32_t probeSpacing;
		uint32_t probeAreaTiles;
		uint32_t changeCount;
		uint32_t pad[2];
		vec4p changes[GI_MAX_CHANGES];
	};

	//what the stages of global illumination share: the mode, the environment, the light trees, where light changes, and for how many frames nothing has changed.
	//The passes average their results over these frames, and record nothing once there were Realtime.GI.SettleFrames of them. The reflections use the same
	//count, also in GI_MODE_OFF
	class RealtimeGIData
	{
	public:
		RealtimeGIData();

		void init(CRenderer* renderer, RenderResourcesPool* pipelineLifetimeResources, const RealtimeSceneResources* sceneResources, const RealtimeLightData* lightData);
		void shutdown();
		//after the scene resources and the lights
		JobHandle update(JobScheduler& jobs);

		//false without ray queries, then the mode is always GI_MODE_OFF
		bool isSupported() const { return m_supported; }
		//GI_MODE_*
		uint32_t getMode() const;
		bool usesWorldCache() const { return getMode() == GI_MODE_CACHE || usesProbes() || usesRayTracedReflections(); }
		//whether the indirect light of pixels comes from GIPixelStage, not from GIReferenceStage
		bool usesPixelStage() const { return getMode() == GI_MODE_CACHE || usesProbes(); }
		bool usesProbes() const { return getMode() == GI_MODE_PROBES; }
		//whether ReflectionStage traces rays
		bool usesReflections() const { return usesScreenTracedReflections() || usesRayTracedReflections(); }
		bool usesScreenTracedReflections() const { return m_screenTraceVar.get() != 0; }
		bool usesRayTracedReflections() const { return m_rayTracedReflectionsVar.get() != 0 && getMode() != GI_MODE_OFF; }
		//pixels per side of a tile with one probe
		uint32_t getProbeSpacing() const;
		//tiles per side of an area, 1, 2, 4 or 8
		uint32_t getProbeAreaTiles() const;
		//0: no limit
		uint32_t getProbeUpdateBudget() const;
		//After update: whether the passes have to run in this frame. Otherwise their results stay as they are. Also true in GI_MODE_OFF if there are
		//reflections
		bool isRunning() const { return m_running; }
		//after update: something changed, so averages of earlier frames are wrong
		bool hasChanged() const { return m_changed; }
		//after update: pixels may show other surfaces than in the previous frame, or the same ones at another place
		bool haveVisibleSurfacesChanged() const { return m_visibleSurfacesChanged; }

		BufferViewHandle getConstantsView() { return m_constants.getView(); }
		//only up to date in modes other than GI_MODE_OFF
		const RealtimeLightTree& getLightTree() const { return m_lightTree; }
		//nullptr if there is none that shaders can use
		const Texture* getEnvironment() const;
		//false in the first frame after others without this pipeline. The environment could have been replaced by one at the same address
		bool hasHistory() const;

	private:

		static const uint32_t MAX_REFLECTION_SETTINGS = 24;

		//everything the light in the scene depends on, apart from moving surfaces
		struct Inputs
		{
			uint64_t viewVersion;
			uint64_t meshVersion;
			uint64_t materialVersion;
			uint64_t textureVersion;
			uint64_t renderObjectVersion;
			uint64_t lightVersion;
			const Texture* environment;
			float environmentIntensity;
			float ambient;
			float lightCutoff;
			float cacheCellScale;
			uint32_t probeSpacing;
			uint32_t mode;
			uint32_t referencePaths;
			uint32_t referenceEnvironment;
			//0 without reflections, which show what the lighting pass has drawn. Otherwise a bit for each way to trace them
			uint32_t usesReflections;
			uint32_t debugView;
			uint32_t reflectionSettings[MAX_REFLECTION_SETTINGS];

			//what differs, nullptr if nothing does
			const char* findDifference(const Inputs& o) const;
		};

		Inputs gatherInputs() const;
		//what the light depends on that is not the same as in the previous frame, nullptr if nothing changed
		const char* findChange(const Inputs& inputs) const;
		void updateConstants(const Inputs& inputs);
		uint32_t getChangeDuration() const;
		void prepareChanges(const Inputs& inputs);
		void logRunning(const Inputs& inputs, const char* change) const;
		void uploadConstants();

		CRenderer* m_renderer;
		const RealtimeSceneResources* m_sceneResources;
		const RealtimeLightData* m_lightData;
		RealtimeLightTree m_lightTree;
		RealtimeGIChanges m_changes;
		RealtimeGIChanges::Inputs m_changeInputs;
		FixedSizeGpuBufferHelper<GIConstants> m_constants;
		OptionsVarHandle m_modeVar;
		IntVarHandle m_settleFramesVar;
		IntVarHandle m_referencePathsVar;
		OptionsVarHandle m_referenceEnvironmentVar;
		TextureVarHandle m_environmentVar;
		FloatVarHandle m_environmentIntensityVar;
		FloatVarHandle m_ambientVar;
		FloatVarHandle m_lightCutoffVar;
		FloatVarHandle m_cacheCellScaleVar;
		IntVarHandle m_cacheUpdateBudgetVar;
		IntVarHandle m_renderResolutionVar;
		OptionsVarHandle m_probeSpacingVar;
		IntVarHandle m_probeAreaSizeVar;
		IntVarHandle m_probeUpdateBudgetVar;
		OptionsVarHandle m_logStatsVar;
		OptionsVarHandle m_screenTraceVar;
		OptionsVarHandle m_rayTracedReflectionsVar;
		OptionsVarHandle m_debugViewVar;
		OptionsVarHandle m_logReflectionStatsVar;
		Vector<const void*> m_reflectionSettings; //values of variables, 4 bytes each
		bool m_supported;
		bool m_warnedUnsupported;
		bool m_running;
		bool m_changed;
		bool m_visibleSurfacesChanged;
		uint32_t m_averagedFrames;
		//only counts frames in which the passes run, so nothing gets older while they don't
		uint32_t m_frame;
		Inputs m_lastInputs;
	};
}
