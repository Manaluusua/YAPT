#pragma once

#include <Math/Math.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>

namespace YAPT
{
	class CRenderer;
	struct PunctualLightParameters;

	//keep in sync with realtime/realtimeLights.hlsl
	struct RealtimeLightGPU
	{
		vec4p positionRange; //range: where the light's irradiance falls below Realtime.Lights.LuminanceCutoff, 0 for directional lights
		vec4p directionCosOuter; //emission direction
		vec4p intensityCosInner; //color * intensity
		uint32_t type; //LIGHT_TYPE_*
		uint32_t flags; //REALTIME_LIGHT_FLAG_*
		uint32_t pad[2];
	};

	//the punctual lights of the scene as RealtimeLightGPU, re-uploaded when a light or the luminance cutoff changes
	class RealtimeLightData
	{
	public:
		RealtimeLightData();
		~RealtimeLightData();

		void init(CRenderer* renderer);
		void shutdown();
		void update();

		BufferViewHandle getLightsView() const { return m_lights.getBufferViewHandle(); }
		uint32_t getLightCount() const { return m_lightCount; }
		uint32_t getDirectionalLightCount() const { return m_directionalLightCount; }
		//bumped whenever the lights are written again
		uint64_t getVersion() const { return m_version; }
		//the range in RealtimeLightGPU
		float getLightRange(const PunctualLightParameters& light) const;
		float getLuminanceCutoff() const { return m_lastLuminanceCutoff; }

		static float computeRange(const vec3& intensity, float luminanceCutoff);

	private:
		CRenderer* m_renderer;
		DynamicSizeGpuBufferHelper<RealtimeLightGPU> m_lights;
		FloatVarHandle m_luminanceCutoffVar;
		uint32_t m_lightCount;
		uint32_t m_directionalLightCount;
		uint64_t m_version;
		uint64_t m_lastLightVersion;
		float m_lastLuminanceCutoff;
		bool m_firstUpdate;
	};
}
