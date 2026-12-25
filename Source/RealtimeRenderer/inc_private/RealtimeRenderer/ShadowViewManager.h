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
		ivec2p gridOrigin; //ShadowPoseStage computes it
		uint32_t tilesPerAxis;
		uint32_t firstTile;
		uint32_t type;
		uint32_t lightIndex;
		uint32_t serial;
		uint32_t layout;
		uint32_t firstView;
		uint32_t viewsPerPose;
		uint32_t pose;
		uint32_t pad;
	};

	//the shadow views of every shadow casting light as the light is now, and the slots they use: every light has a block of view slots
	//and slots in the tile table (SHADOW_MAX_TILES shared by all views), both kept while its tile layout stays the same. Its views'
	//serial changes whenever the light changes. The block has room for two poses of the light, each with its own tiles:
	//ShadowPoseStage keeps rendering and sampling the previous one until the new one is complete. A light gets the tiles of the
	//second pose the first time it changes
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
		//by light index: first view slot, views per pose
		BufferViewHandle getLightViewsView() const { return m_lightViews.getBufferViewHandle(); }
		//slots [0, getViewCount()) cover every view, the unused ones in between have no tiles. getViewsView has at least one entry
		uint32_t getViewCount() const { return m_viewSlots.getEnd(); }
		//slots [0, getTileCount()) cover every allocated tile
		uint32_t getTileCount() const { return m_tileSlots.getEnd(); }
		//see requiredShadowTileLevel in shadowCommon.hlsl
		float getTexelScale() const { return m_texelScale; }
		//every view gets a new serial at the next update, so every tile's pages are rendered again
		void invalidateAll() { ++m_settingsVersion; }

	private:

		//first fit ranges of the slots [0, capacity)
		class SlotRanges
		{
		public:
			explicit SlotRanges(uint32_t capacity);
			bool allocate(uint32_t count, uint32_t& first);
			void free(uint32_t first, uint32_t count);
			void clear();
			uint32_t getEnd() const { return m_end; }

		private:
			std::map<uint32_t, uint32_t> m_free; //first -> count, coalesced
			uint32_t m_capacity;
			uint32_t m_end;
		};

		struct LightState
		{
			uint32_t firstTile[2] = {}; //per pose
			bool hasSecondPose = false;
			uint32_t firstView = 0;
			uint32_t layout = 0;
			uint32_t tileCount = 0; //per pose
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
		void writeViews(const PunctualLightParameters& light, uint32_t lightIndex, const LightState& state, float range);
		bool allocateLight(LightState& state, const Layout& layout);
		void releaseLight(LightState& state);

		CRenderer* m_renderer;
		DynamicSizeGpuBufferHelper<ShadowViewGPU> m_views;
		DynamicSizeGpuBufferHelper<uvec2p> m_lightViews;
		std::vector<ShadowViewGPU> m_viewData;
		std::vector<uvec2p> m_lightViewData;

		std::unordered_map<uint32_t, LightState> m_lights; //by PunctualLightParameters::lightId
		SlotRanges m_tileSlots;
		SlotRanges m_viewSlots;
		uint32_t m_nextSerial;
		uint32_t m_nextLayout;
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
