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
		m_tileSlots(SHADOW_MAX_TILES),
		m_viewSlots(SHADOW_MAX_VIEWS),
		m_nextSerial(0),
		m_nextLayout(0),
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
		m_tileSlots.clear();
		m_viewSlots.clear();
	}

	ShadowViewManager::SlotRanges::SlotRanges(uint32_t capacity)
		:m_capacity(capacity),
		m_end(0)
	{

	}

	void ShadowViewManager::SlotRanges::clear()
	{
		m_free.clear();
		m_end = 0;
	}

	bool ShadowViewManager::SlotRanges::allocate(uint32_t count, uint32_t& first)
	{
		for (auto it = m_free.begin(); it != m_free.end(); ++it)
		{
			if (it->second < count)
			{
				continue;
			}
			first = it->first;
			uint32_t remaining = it->second - count;
			m_free.erase(it);
			if (remaining > 0)
			{
				m_free[first + count] = remaining;
			}
			return true;
		}
		if (m_end + count > m_capacity)
		{
			return false;
		}
		first = m_end;
		m_end += count;
		return true;
	}

	void ShadowViewManager::SlotRanges::free(uint32_t first, uint32_t count)
	{
		auto next = m_free.lower_bound(first);
		if (next != m_free.end() && first + count == next->first)
		{
			count += next->second;
			next = m_free.erase(next);
		}
		if (next != m_free.begin())
		{
			auto previous = std::prev(next);
			if (previous->first + previous->second == first)
			{
				first = previous->first;
				count += previous->second;
				m_free.erase(previous);
			}
		}

		if (first + count == m_end)
		{
			m_end = first;
		}
		else
		{
			m_free[first] = count;
		}
	}

	bool ShadowViewManager::allocateLight(LightState& state, const Layout& layout)
	{
		uint32_t tileCount = layout.viewCount * layout.tilesPerAxis * layout.tilesPerAxis;
		if (!m_tileSlots.allocate(tileCount, state.firstTile[0]))
		{
			return false;
		}
		if (!m_viewSlots.allocate(layout.viewCount * 2, state.firstView))
		{
			m_tileSlots.free(state.firstTile[0], tileCount);
			return false;
		}
		state.tileCount = tileCount;
		state.viewCount = layout.viewCount;
		state.tilesPerAxis = layout.tilesPerAxis;
		state.layout = ++m_nextLayout;
		return true;
	}

	void ShadowViewManager::releaseLight(LightState& state)
	{
		if (state.tileCount > 0)
		{
			m_tileSlots.free(state.firstTile[0], state.tileCount);
			m_viewSlots.free(state.firstView, state.viewCount * 2);
			if (state.hasSecondPose)
			{
				m_tileSlots.free(state.firstTile[1], state.tileCount);
			}
		}
		state.tileCount = 0;
		state.viewCount = 0;
		state.tilesPerAxis = 0;
		state.hasSecondPose = false;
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

	//the light's views in both of its poses, ShadowPoseStage picks which of them it takes over
	void ShadowViewManager::writeViews(const PunctualLightParameters& light, uint32_t lightIndex, const LightState& state, float range)
	{
		ShadowViewGPU view = {};
		view.tilesPerAxis = state.tilesPerAxis;
		view.lightIndex = lightIndex;
		view.serial = state.serial;
		view.layout = state.layout;
		view.firstView = state.firstView;
		view.viewsPerPose = state.viewCount;
		m_viewData.resize(glm::max(m_viewData.size(), size_t(state.firstView + 2 * state.viewCount)));
		uint32_t tilesPerView = state.tilesPerAxis * state.tilesPerAxis;
		vec3 position = vec3(light.positionWS);
		vec3 direction = vec3(light.directionWS);
		auto writeView = [&](uint32_t index)
		{
			uint32_t poseCount = state.hasSecondPose ? 2 : 1;
			for (uint32_t pose = 0; pose < poseCount; ++pose)
			{
				view.pose = pose;
				view.firstTile = state.firstTile[pose] + index * tilesPerView;
				m_viewData[state.firstView + pose * state.viewCount + index] = view;
			}
		};

		if (light.type == LightType::DIRECTIONAL)
		{
			//world aligned tiles in light space, so moving the camera only shifts the grids
			view.type = SHADOW_VIEW_TYPE_DIRECTIONAL;
			view.worldToLight = lightSpaceMatrix(direction, vec3(0.f));
			for (uint32_t level = 0; level < state.viewCount; ++level)
			{
				float tileSize = glm::max(m_firstLevelExtentVar.get(), 1e-3f) * float(1u << level) / float(state.tilesPerAxis);
				view.params = vec4p(tileSize, 0.5f / glm::max(m_directionalDepthRangeVar.get(), 1.f), 0.f, 0.f);
				writeView(level);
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
			writeView(0);
			return;
		}

		//cube faces in the order shadowCommon.hlsl selects them
		const vec3 faceDirections[6] = { vec3(1.f, 0.f, 0.f), vec3(-1.f, 0.f, 0.f), vec3(0.f, 1.f, 0.f), vec3(0.f, -1.f, 0.f), vec3(0.f, 0.f, 1.f), vec3(0.f, 0.f, -1.f) };
		for (uint32_t face = 0; face < 6; ++face)
		{
			view.worldToLight = lightSpaceMatrix(faceDirections[face], position);
			view.params = vec4p(1.f, nearPlane, range, 0.f);
			writeView(face);
		}
	}

	void ShadowViewManager::update(const RenderView& view, uvec2 renderResolution)
	{
		uint64_t frame = m_renderer->getFrameIndex();
		const mat4& projection = view.getProjection();
		float pixelAngle = 2.f / (glm::max(glm::abs(projection[1][1]), 1e-6f) * float(glm::max(renderResolution.y, 1u)));
		m_texelScale = glm::max(m_resolutionScaleVar.get(), 1e-3f) / (float(SHADOW_PAGE_SIZE) * pixelAngle);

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
				if (!allocateLight(state, layout))
				{
					if (!m_warnedFull)
					{
						YAPT_LOG_WARNING("Realtime shadows: the tile table (%u tiles) or the view table (%u views) is full, a light gets no shadows", (uint32_t)SHADOW_MAX_TILES, (uint32_t)SHADOW_MAX_VIEWS);
						m_warnedFull = true;
					}
					continue;
				}
			}
			if (relayout || state.changeVersion != light.changeVersion || state.shape != shape || state.settingsVersion != m_settingsVersion)
			{
				//without tiles for it the light's pages are replaced in place
				if (!relayout && !state.hasSecondPose)
				{
					state.hasSecondPose = m_tileSlots.allocate(state.tileCount, state.firstTile[1]);
				}
				state.serial = ++m_nextSerial;
				state.changeVersion = light.changeVersion;
				state.shape = shape;
				state.settingsVersion = m_settingsVersion;
			}

			m_lightViewData[i] = uvec2p(state.firstView, state.viewCount);
			writeViews(light, i, state, range);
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

		m_viewData.resize(glm::max(getViewCount(), 1u));
		if (m_views.getAllocatedEntryCount() < m_viewData.size())
		{
			m_views.allocate(m_viewData.size() * 2, "RealtimeShadowViews");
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
