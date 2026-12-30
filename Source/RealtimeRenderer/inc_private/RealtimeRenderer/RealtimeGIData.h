#pragma once

#include <Math/Math.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>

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
		uint32_t lightCount;
		uint32_t referencePaths;
		uint32_t environmentType;
		uint32_t environmentTexture;
		float environmentIntensity;
		float ambient;
	};

	//what the stages of global illumination share: the mode, the environment, and for how many frames nothing has changed.
	//The passes average their results over these frames, and record nothing once there were Realtime.GI.SettleFrames of them
	class RealtimeGIData
	{
	public:
		RealtimeGIData();

		void init(CRenderer* renderer, RenderResourcesPool* pipelineLifetimeResources, const RealtimeSceneResources* sceneResources, const RealtimeLightData* lightData);
		//after the scene resources and the lights
		void update();

		//false without ray queries, then the mode is always GI_MODE_OFF
		bool isSupported() const { return m_supported; }
		//GI_MODE_*
		uint32_t getMode() const;
		//after update: whether the passes have to run in this frame. Otherwise their results stay as they are
		bool isRunning() const { return m_running; }

		BufferViewHandle getConstantsView() { return m_constants.getView(); }

	private:

		//everything the light in the scene depends on, apart from moving surfaces
		struct Inputs
		{
			uint64_t viewVersion;
			uint64_t meshVersion;
			uint64_t materialVersion;
			uint64_t renderObjectVersion;
			uint64_t lightVersion;
			const Texture* environment;
			float environmentIntensity;
			float ambient;
			float lightCutoff;
			uint32_t mode;
			uint32_t referencePaths;

			bool operator==(const Inputs& o) const;
		};

		Inputs gatherInputs() const;
		void updateConstants(const Inputs& inputs);

		CRenderer* m_renderer;
		const RealtimeSceneResources* m_sceneResources;
		const RealtimeLightData* m_lightData;
		FixedSizeGpuBufferHelper<GIConstants> m_constants;
		OptionsVarHandle m_modeVar;
		IntVarHandle m_settleFramesVar;
		IntVarHandle m_referencePathsVar;
		TextureVarHandle m_environmentVar;
		FloatVarHandle m_environmentIntensityVar;
		FloatVarHandle m_ambientVar;
		FloatVarHandle m_lightCutoffVar;
		bool m_supported;
		bool m_warnedUnsupported;
		bool m_running;
		uint32_t m_averagedFrames;
		Inputs m_lastInputs;
	};
}
