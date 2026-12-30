#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/LightManager.h>
#include <lightTypes.h>

namespace YAPT
{
	//keep in sync with realtime/realtimeLights.hlsl
	static constexpr uint32_t REALTIME_LIGHT_FLAG_CAST_SHADOW = 0x1u;

	RealtimeLightData::RealtimeLightData()
		:m_renderer(nullptr),
		m_lights(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_lightCount(0),
		m_directionalLightCount(0),
		m_version(0),
		m_lastLightVersion(0),
		m_lastLuminanceCutoff(0.f),
		m_firstUpdate(true)
	{

	}

	RealtimeLightData::~RealtimeLightData()
	{

	}

	void RealtimeLightData::init(CRenderer* renderer)
	{
		m_renderer = renderer;
		m_lights.init(renderer->getGfxHandle());
		m_luminanceCutoffVar = renderer->getConcreteRendererConfiguration().getFloatVariable(RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF);
		m_lightCount = 0;
		m_firstUpdate = true;
	}

	void RealtimeLightData::shutdown()
	{
		m_lights.free();
	}

	float RealtimeLightData::computeRange(const vec3& intensity, float luminanceCutoff)
	{
		float maxIntensity = glm::max(intensity.x, glm::max(intensity.y, intensity.z));
		return glm::sqrt(glm::max(maxIntensity, 0.f) / glm::max(luminanceCutoff, 1e-8f));
	}

	float RealtimeLightData::getLightRange(const PunctualLightParameters& light) const
	{
		return light.type == LightType::DIRECTIONAL ? 0.f : computeRange(vec3(light.intensity), m_lastLuminanceCutoff);
	}

	void RealtimeLightData::update()
	{
		const LightManager& lightMngr = *m_renderer->getLightManager();
		uint64_t lightVersion = lightMngr.getPunctualLightVersion();
		float luminanceCutoff = m_luminanceCutoffVar.get();
		if (!m_firstUpdate && lightVersion == m_lastLightVersion && luminanceCutoff == m_lastLuminanceCutoff)
		{
			return;
		}
		m_firstUpdate = false;
		m_lastLightVersion = lightVersion;
		m_lastLuminanceCutoff = luminanceCutoff;
		++m_version;

		const PunctualLightParameters* lights = lightMngr.getAllPunctualLights();
		m_lightCount = (uint32_t)lightMngr.getPunctualLightCount();

		size_t entryCount = glm::max(m_lightCount, 1u);
		if (m_lights.getAllocatedEntryCount() < entryCount)
		{
			m_lights.allocate(entryCount, "RealtimeLights");
		}

		RealtimeLightGPU* dst = reinterpret_cast<RealtimeLightGPU*>(m_lights.map(0, entryCount));
		memset(dst, 0, entryCount * sizeof(RealtimeLightGPU));
		m_directionalLightCount = 0;
		for (uint32_t i = 0; i < m_lightCount; ++i)
		{
			const PunctualLightParameters& src = lights[i];
			uint32_t type = LIGHT_TYPE_POINT;
			switch (src.type)
			{
			case LightType::POINT: type = LIGHT_TYPE_POINT; break;
			case LightType::SPOT: type = LIGHT_TYPE_SPOT; break;
			case LightType::DIRECTIONAL: type = LIGHT_TYPE_DIRECTIONAL; break;
			}
			m_directionalLightCount += type == LIGHT_TYPE_DIRECTIONAL ? 1 : 0;

			RealtimeLightGPU& light = dst[i];
			light.positionRange = vec4p(src.positionWS.x, src.positionWS.y, src.positionWS.z, getLightRange(src));
			light.directionCosOuter = vec4p(src.directionWS.x, src.directionWS.y, src.directionWS.z, src.cosOuterAngle);
			light.intensityCosInner = vec4p(src.intensity.x, src.intensity.y, src.intensity.z, src.cosInnerAngle);
			light.type = type;
			light.flags = src.castShadow != 0 ? REALTIME_LIGHT_FLAG_CAST_SHADOW : 0;
		}
		m_lights.unmap();
	}
}
