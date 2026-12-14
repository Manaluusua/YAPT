#include <RealtimeRenderer/ShadowViewManager.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/RenderView.h>
#include <Common/Logger.h>

namespace YAPT
{
	namespace
	{
		const float MAX_SPOT_SHADOW_HALF_ANGLE = glm::radians(85.f);
		const uint32_t MAX_SPOT_TILES_PER_AXIS = 16;
		const uint32_t MAX_POINT_TILES_PER_AXIS = 8;
		const uint32_t MAX_CLIPMAP_LEVELS = 16;
		const uint32_t MIN_DIRECTIONAL_TILES_PER_AXIS = 4;
		const uint32_t MAX_DIRECTIONAL_TILES_PER_AXIS = 32;

		//rows: x, y and z = forward of the light space, translated so that origin is at the light
		mat4 lightSpaceMatrix(const vec3& forward, const vec3& origin)
		{
			vec3 up = glm::abs(forward.y) > 0.99f ? vec3(1.f, 0.f, 0.f) : vec3(0.f, 1.f, 0.f);
			vec3 x = glm::normalize(glm::cross(up, forward));
			vec3 y = glm::cross(forward, x);
			mat3 rotation = glm::transpose(mat3(x, y, forward));
			mat4 m(rotation);
			m[3] = vec4(-(rotation * origin), 1.f);
			return m;
		}
	}

	ShadowViewManager::ShadowViewManager()
		:m_renderer(nullptr),
		m_views(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_lightViews(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_tileHighWater(0),
		m_nextSerial(0),
		m_viewCount(0),
		m_settingsVersion(0),
		m_settings(-1.f),
		m_warnedFull(false),
		m_texelScale(1.f)
	{

	}

	ShadowViewManager::~ShadowViewManager()
	{

	}

	void ShadowViewManager::init(CRenderer* renderer)
	{
		m_renderer = renderer;
		m_views.init(renderer->getGfxHandle());
		m_lightViews.init(renderer->getGfxHandle());

		CRendererConfiguration& config = renderer->getConcreteRendererConfiguration();
		m_enableVar = config.getOptionsVariable(RVARNAME_REALTIME_SHADOWS_ENABLE);
		m_resolutionScaleVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_RESOLUTION_SCALE);
		m_localTileWorldSizeVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_LOCAL_TILE_WORLD_SIZE);
		m_clipmapLevelsVar = config.getIntVariable(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_CLIPMAP_LEVELS);
		m_firstLevelExtentVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_FIRST_LEVEL_EXTENT);
		m_directionalTilesPerAxisVar = config.getIntVariable(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_TILES_PER_AXIS);
		m_directionalDepthRangeVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_DEPTH_RANGE);
		m_constantBiasVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_CONSTANT_BIAS);
		m_directionalSlopeBiasVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_SLOPE_BIAS);
		m_localSlopeBiasVar = config.getFloatVariable(RVARNAME_REALTIME_SHADOWS_LOCAL_SLOPE_BIAS);
		m_luminanceCutoffVar = config.getFloatVariable(RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF);
	}

	void ShadowViewManager::shutdown()
	{
		m_views.free();
		m_lightViews.free();
		m_lights.clear();
		m_freeTiles.clear();
		m_tileHighWater = 0;
	}

	bool ShadowViewManager::allocateTiles(uint32_t count, uint32_t& firstTile)
	{
		for (auto it = m_freeTiles.begin(); it != m_freeTiles.end(); ++it)
		{
			if (it->second < count)
			{
				continue;
			}
			firstTile = it->first;
			uint32_t remaining = it->second - count;
			m_freeTiles.erase(it);
			if (remaining > 0)
			{
				m_freeTiles[firstTile + count] = remaining;
			}
			return true;
		}
		if (m_tileHighWater + count > SHADOW_MAX_TILES)
		{
			return false;
		}
		firstTile = m_tileHighWater;
		m_tileHighWater += count;
		return true;
	}

	void ShadowViewManager::freeTiles(uint32_t firstTile, uint32_t count)
	{
		auto next = m_freeTiles.lower_bound(firstTile);
		if (next != m_freeTiles.end() && firstTile + count == next->first)
		{
			count += next->second;
			next = m_freeTiles.erase(next);
		}
		if (next != m_freeTiles.begin())
		{
			auto previous = std::prev(next);
			if (previous->first + previous->second == firstTile)
			{
				firstTile = previous->first;
				count += previous->second;
				m_freeTiles.erase(previous);
			}
		}

		if (firstTile + count == m_tileHighWater)
		{
			m_tileHighWater = firstTile;
		}
		else
		{
			m_freeTiles[firstTile] = count;
		}
	}

	void ShadowViewManager::releaseLight(LightState& state)
	{
		if (state.tileCount > 0)
		{
			freeTiles(state.firstTile, state.tileCount);
		}
		state.tileCount = 0;
		state.viewCount = 0;
		state.tilesPerAxis = 0;
	}

	ShadowViewManager::Layout ShadowViewManager::computeLayout(const PunctualLightParameters& light, float range) const
	{
		float tileWorldSize = glm::max(m_localTileWorldSizeVar.get(), 1e-3f);
		Layout layout;
		switch (light.type)
		{
		case LightType::DIRECTIONAL:
			layout.viewCount = (uint32_t)glm::clamp(m_clipmapLevelsVar.get(), 1, (int32_t)MAX_CLIPMAP_LEVELS);
			layout.tilesPerAxis = (uint32_t)glm::clamp(m_directionalTilesPerAxisVar.get(), (int32_t)MIN_DIRECTIONAL_TILES_PER_AXIS, (int32_t)MAX_DIRECTIONAL_TILES_PER_AXIS);
			break;
		case LightType::SPOT:
		{
			float tanHalfFov = glm::tan(glm::min(glm::acos(glm::clamp(light.cosOuterAngle, -1.f, 1.f)), MAX_SPOT_SHADOW_HALF_ANGLE));
			layout.viewCount = 1;
			layout.tilesPerAxis = (uint32_t)glm::clamp(glm::ceil(2.f * range * tanHalfFov / tileWorldSize), 1.f, (float)MAX_SPOT_TILES_PER_AXIS);
			break;
		}
		default:
			layout.viewCount = 6;
			layout.tilesPerAxis = (uint32_t)glm::clamp(glm::ceil(2.f * range / tileWorldSize), 1.f, (float)MAX_POINT_TILES_PER_AXIS);
			break;
		}
		return layout;
	}

	void ShadowViewManager::addViews(const PunctualLightParameters& light, uint32_t lightIndex, const LightState& state, float range, const vec3& cameraPositionWS)
	{
		ShadowViewGPU view = {};
		view.tilesPerAxis = state.tilesPerAxis;
		view.lightIndex = lightIndex;
		view.serial = state.serial;
		uint32_t tilesPerView = state.tilesPerAxis * state.tilesPerAxis;
		vec3 position = vec3(light.positionWS);
		vec3 direction = vec3(light.directionWS);

		if (light.type == LightType::DIRECTIONAL)
		{
			//world aligned tiles in light space, so moving the camera only shifts the grids
			mat4 worldToLight = lightSpaceMatrix(direction, vec3(0.f));
			vec3 cameraLS = vec3(worldToLight * vec4(cameraPositionWS, 1.f));
			view.type = SHADOW_VIEW_TYPE_DIRECTIONAL;
			view.worldToLight = worldToLight;
			for (uint32_t level = 0; level < state.viewCount; ++level)
			{
				float tileSize = glm::max(m_firstLevelExtentVar.get(), 1e-3f) * float(1u << level) / float(state.tilesPerAxis);
				ivec2 cameraTile = ivec2(glm::floor(vec2(cameraLS) / tileSize));
				view.gridOrigin = cameraTile - ivec2(int32_t(state.tilesPerAxis / 2));
				view.params = vec4p(tileSize, 0.5f / glm::max(m_directionalDepthRangeVar.get(), 1.f), 0.f, 0.f);
				view.firstTile = state.firstTile + level * tilesPerView;
				m_viewData.push_back(view);
			}
			return;
		}

		float nearPlane = glm::max(range * 0.0025f, 0.01f);
		view.type = SHADOW_VIEW_TYPE_PERSPECTIVE;
		if (light.type == LightType::SPOT)
		{
			float tanHalfFov = glm::tan(glm::min(glm::acos(glm::clamp(light.cosOuterAngle, -1.f, 1.f)), MAX_SPOT_SHADOW_HALF_ANGLE));
			view.worldToLight = lightSpaceMatrix(direction, position);
			view.params = vec4p(tanHalfFov, nearPlane, range, 0.f);
			view.firstTile = state.firstTile;
			m_viewData.push_back(view);
			return;
		}

		//cube faces in the order shadowCommon.hlsl selects them
		const vec3 faceDirections[6] = { vec3(1.f, 0.f, 0.f), vec3(-1.f, 0.f, 0.f), vec3(0.f, 1.f, 0.f), vec3(0.f, -1.f, 0.f), vec3(0.f, 0.f, 1.f), vec3(0.f, 0.f, -1.f) };
		for (uint32_t face = 0; face < 6; ++face)
		{
			view.worldToLight = lightSpaceMatrix(faceDirections[face], position);
			view.params = vec4p(1.f, nearPlane, range, 0.f);
			view.firstTile = state.firstTile + face * tilesPerView;
			m_viewData.push_back(view);
		}
	}

	void ShadowViewManager::update(const RenderView& view, uvec2 renderResolution)
	{
		uint64_t frame = m_renderer->getFrameIndex();
		const mat4& projection = view.getProjection();
		float pixelAngle = 2.f / (glm::max(glm::abs(projection[1][1]), 1e-6f) * float(glm::max(renderResolution.y, 1u)));
		m_texelScale = glm::max(m_resolutionScaleVar.get(), 1e-3f) / (float(SHADOW_PAGE_SIZE) * pixelAngle);
		vec3 cameraPositionWS = vec3(glm::inverse(view.getView())[3]);

		const LightManager& lightMngr = *m_renderer->getLightManager();
		const PunctualLightParameters* lights = lightMngr.getAllPunctualLights();
		uint32_t lightCount = (uint32_t)lightMngr.getPunctualLightCount();
		bool enabled = m_enableVar.get() != 0;
		float luminanceCutoff = m_luminanceCutoffVar.get();
		float firstLevelExtent = m_firstLevelExtentVar.get();
		vec4 settings(m_directionalDepthRangeVar.get(), m_constantBiasVar.get(), m_directionalSlopeBiasVar.get(), m_localSlopeBiasVar.get());
		if (settings != m_settings)
		{
			m_settings = settings;
			++m_settingsVersion;
		}

		m_viewData.clear();
		m_lightViewData.assign(glm::max(lightCount, 1u), uvec2p(0, 0));
		for (uint32_t i = 0; i < lightCount && enabled; ++i)
		{
			const PunctualLightParameters& light = lights[i];
			if (light.castShadow == 0)
			{
				continue;
			}
			float range = light.type == LightType::DIRECTIONAL ? 0.f : RealtimeLightData::computeRange(vec3(light.intensity), luminanceCutoff);
			//what the tiles show depends on it besides the light itself
			float shape = light.type == LightType::DIRECTIONAL ? firstLevelExtent : range;
			Layout layout = computeLayout(light, range);

			LightState& state = m_lights[light.lightId];
			state.lastSeenFrame = frame;
			bool relayout = state.tileCount == 0 || state.viewCount != layout.viewCount || state.tilesPerAxis != layout.tilesPerAxis;
			if (relayout)
			{
				releaseLight(state);
				uint32_t tileCount = layout.viewCount * layout.tilesPerAxis * layout.tilesPerAxis;
				if (!allocateTiles(tileCount, state.firstTile))
				{
					if (!m_warnedFull)
					{
						YAPT_LOG_WARNING("Realtime shadows: the tile table (%u tiles) is full, a light with %u tiles gets no shadows", (uint32_t)SHADOW_MAX_TILES, tileCount);
						m_warnedFull = true;
					}
					continue;
				}
				state.tileCount = tileCount;
				state.viewCount = layout.viewCount;
				state.tilesPerAxis = layout.tilesPerAxis;
			}
			if (relayout || state.changeVersion != light.changeVersion || state.shape != shape || state.settingsVersion != m_settingsVersion)
			{
				state.serial = ++m_nextSerial;
				state.changeVersion = light.changeVersion;
				state.shape = shape;
				state.settingsVersion = m_settingsVersion;
			}

			m_lightViewData[i] = uvec2p((uint32_t)m_viewData.size(), state.viewCount);
			addViews(light, i, state, range, cameraPositionWS);
		}

		for (auto it = m_lights.begin(); it != m_lights.end();)
		{
			if (it->second.lastSeenFrame != frame)
			{
				releaseLight(it->second);
				it = m_lights.erase(it);
			}
			else
			{
				++it;
			}
		}

		m_viewCount = (uint32_t)m_viewData.size();
		size_t viewCount = glm::max(m_viewData.size(), size_t(1));
		if (m_views.getAllocatedEntryCount() < viewCount)
		{
			m_views.allocate(viewCount * 2, "RealtimeShadowViews");
		}
		if (m_viewData.empty())
		{
			m_viewData.push_back(ShadowViewGPU{});
		}
		memcpy(m_views.map(0, m_viewData.size()), m_viewData.data(), m_viewData.size() * sizeof(ShadowViewGPU));
		m_views.unmap();

		if (m_lightViews.getAllocatedEntryCount() < m_lightViewData.size())
		{
			m_lightViews.allocate(m_lightViewData.size() * 2, "RealtimeLightShadowViews");
		}
		memcpy(m_lightViews.map(0, m_lightViewData.size()), m_lightViewData.data(), m_lightViewData.size() * sizeof(uvec2p));
		m_lightViews.unmap();
	}
}
