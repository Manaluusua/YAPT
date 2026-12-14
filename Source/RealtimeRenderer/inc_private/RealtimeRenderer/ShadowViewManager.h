#pragma once

#include <Math/Math.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <realtime/shadowTypes.h>
#include <unordered_map>
#include <map>
#include <vector>

namespace YAPT
{
	class CRenderer;
	class RenderView;
	struct PunctualLightParameters;

	//keep in sync with realtime/shadowCommon.hlsl
	struct ShadowViewGPU
	{
		mat4p worldToLight;
		vec4p params;
		ivec2p gridOrigin;
		uint32_t tilesPerAxis;
		uint32_t firstTile;
		uint32_t type;
		uint32_t lightIndex;
		uint32_t serial;
		uint32_t pad;
	};

	//the shadow views of every shadow casting light and their slots in the tile table (SHADOW_MAX_TILES shared by all views),
	//rebuilt every frame in the order of LightManager::getAllPunctualLights, the same order RealtimeLightData uploads. A light keeps
	//its tile slots while its tile layout stays the same, its views' serial changes whenever the light changes
	class ShadowViewManager
	{
	public:
		ShadowViewManager();
		~ShadowViewManager();

		void init(CRenderer* renderer);
		void shutdown();
		//after RealtimeLightData::update
		void update(const RenderView& view, uvec2 renderResolution);

		BufferViewHandle getViewsView() const { return m_views.getBufferViewHandle(); }
		BufferViewHandle getLightViewsView() const { return m_lightViews.getBufferViewHandle(); }
		//views of this frame, getViewsView has at least one entry even without views
		uint32_t getViewCount() const { return m_viewCount; }
		//slots [0, getTileCount()) cover every allocated tile
		uint32_t getTileCount() const { return m_tileHighWater; }
		//see requiredShadowTileLevel in shadowCommon.hlsl
		float getTexelScale() const { return m_texelScale; }
		//every view gets a new serial at the next update, so every tile's pages are rendered again
		void invalidateAll() { ++m_settingsVersion; }

	private:

		struct LightState
		{
			uint32_t firstTile = 0;
			uint32_t tileCount = 0;
			uint32_t tilesPerAxis = 0;
			uint32_t viewCount = 0;
			uint64_t changeVersion = 0;
			uint32_t serial = 0;
			uint32_t settingsVersion = 0;
			//directional: first clipmap level extent, local: range
			float shape = 0.f;
			uint64_t lastSeenFrame = 0;
		};

		struct Layout
		{
			uint32_t viewCount;
			uint32_t tilesPerAxis;
		};

		Layout computeLayout(const PunctualLightParameters& light, float range) const;
		void addViews(const PunctualLightParameters& light, uint32_t lightIndex, const LightState& state, float range, const vec3& cameraPositionWS);
		bool allocateTiles(uint32_t count, uint32_t& firstTile);
		void freeTiles(uint32_t firstTile, uint32_t count);
		void releaseLight(LightState& state);

		CRenderer* m_renderer;
		DynamicSizeGpuBufferHelper<ShadowViewGPU> m_views;
		DynamicSizeGpuBufferHelper<uvec2p> m_lightViews;
		std::vector<ShadowViewGPU> m_viewData;
		std::vector<uvec2p> m_lightViewData;

		std::unordered_map<uint32_t, LightState> m_lights; //by PunctualLightParameters::lightId
		std::map<uint32_t, uint32_t> m_freeTiles; //first tile -> count, coalesced
		uint32_t m_tileHighWater;
		uint32_t m_nextSerial;
		uint32_t m_viewCount;
		//changes with the settings every page depends on (depth range, biases)
		uint32_t m_settingsVersion;
		vec4 m_settings;
		bool m_warnedFull;
		float m_texelScale;

		OptionsVarHandle m_enableVar;
		FloatVarHandle m_resolutionScaleVar;
		FloatVarHandle m_localTileWorldSizeVar;
		IntVarHandle m_clipmapLevelsVar;
		FloatVarHandle m_firstLevelExtentVar;
		IntVarHandle m_directionalTilesPerAxisVar;
		FloatVarHandle m_directionalDepthRangeVar;
		FloatVarHandle m_constantBiasVar;
		FloatVarHandle m_directionalSlopeBiasVar;
		FloatVarHandle m_localSlopeBiasVar;
		FloatVarHandle m_luminanceCutoffVar;
	};
}
