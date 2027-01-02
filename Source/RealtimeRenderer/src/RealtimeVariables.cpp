#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRendererConfiguration.h>
#include <realtime/gi/giTypes.h>
#include <realtime/reflections/reflectionTypes.h>
#include <realtime/shadowTypes.h>
#include <realtime/subsurfaceTypes.h>

namespace YAPT
{
	void registerRealtimeVariables(CRendererConfiguration& config)
	{
		const char* const debugViews[] = { "Lit", "Instances", "Meshlets", "Depth", "DepthPyramid", "CullPhase", "LightCount", "ShadowTiles", "ShadowAtlas", "ShadowFactor", "DiffuseLighting", "Specular", "SubsurfaceRadius", "FroxelLights", "PoseSlots", "Motion", "Reprojection", "GIIndirect", "GICells", "GIProbes", "GIUpdates", "Reflections", "ReflectionRays", "ReflectionHistory" };
		config.registerOptions(RVARNAME_REALTIME_DEBUG_VIEW, 0, debugViews);

		const char* const offOn[] = { "OFF", "ON" };
		config.registerOptions(RVARNAME_REALTIME_CULLING_FRUSTUM, 1, offOn);
		config.registerOptions(RVARNAME_REALTIME_CULLING_MESHLET_CONE, 1, offOn);
		config.registerOptions(RVARNAME_REALTIME_CULLING_OCCLUSION, 1, offOn);

		config.registerOptions(RVARNAME_REALTIME_LIGHTS_CULLING, 1, offOn);
		config.registerOptions(RVARNAME_REALTIME_LIGHTS_FROXEL_CULLING, 1, offOn);
		config.registerFloat(RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF, 0.01f, 1e-5f, 10.f);
		config.registerFloat(RVARNAME_REALTIME_LIGHTING_AMBIENT, 0.05f, 0.f, 10.f);

		const char* const giModes[] = { "OFF", "REFERENCE", "CACHE", "PROBES" };
		config.registerOptions(RVARNAME_REALTIME_GI_MODE, GI_MODE_PROBES, giModes);
		config.registerInt(RVARNAME_REALTIME_GI_SETTLE_FRAMES, 240, 1, 100000);
		config.registerFloat(RVARNAME_REALTIME_GI_CACHE_CELL_SCALE, 0.04f, 0.005f, 0.2f);
		config.registerInt(RVARNAME_REALTIME_GI_CACHE_UPDATE_BUDGET, 32768, 0, GI_CACHE_CELL_COUNT);
		//RealtimeGIData::getProbeSpacing
		const char* const giProbeSpacings[] = { "AUTO", "4", "8", "16", "32" };
		config.registerOptions(RVARNAME_REALTIME_GI_PROBES_SPACING, 0, giProbeSpacings);
		config.registerInt(RVARNAME_REALTIME_GI_PROBES_AREA_SIZE, 32, 4, 256);
		config.registerInt(RVARNAME_REALTIME_GI_PROBES_UPDATE_BUDGET, 16384, 0, 262144);
		config.registerOptions(RVARNAME_REALTIME_DEBUG_GI_LOG_STATS, 0, offOn);
		config.registerInt(RVARNAME_REALTIME_DEBUG_GI_REFERENCE_PATHS, 1, 1, GI_REFERENCE_MAX_PATHS);
		const char* const giReferenceEnvironments[] = { "FULL", "AVERAGED" };
		config.registerOptions(RVARNAME_REALTIME_DEBUG_GI_REFERENCE_ENVIRONMENT, 0, giReferenceEnvironments);

		config.registerOptions(RVARNAME_REALTIME_REFLECTIONS_SCREEN_TRACE, 0, offOn);
		config.registerOptions(RVARNAME_REALTIME_REFLECTIONS_RAY_TRACING, 0, offOn);
		const char* const reflectionResolutions[] = { "Half", "Full" };
		config.registerOptions(RVARNAME_REALTIME_REFLECTIONS_RESOLUTION, 0, reflectionResolutions);
		config.registerFloat(RVARNAME_REALTIME_REFLECTIONS_MAX_ROUGHNESS, 0.6f, 0.f, 1.f);
		config.registerFloat(RVARNAME_REALTIME_REFLECTIONS_THICKNESS, 0.01f, 0.f, 1.f);
		config.registerOptions(RVARNAME_REALTIME_DEBUG_REFLECTIONS_LOG_STATS, 0, offOn);
		config.registerOptions(RVARNAME_REALTIME_DEBUG_REFLECTIONS_REUSE_RAYS, 1, offOn);
		const char* const reflectionHistories[] = { "OFF", "SURFACE", "REFLECTED" };
		config.registerOptions(RVARNAME_REALTIME_DEBUG_REFLECTIONS_HISTORY, REFLECTION_HISTORY_REFLECTED, reflectionHistories);

		config.registerOptions(RVARNAME_REALTIME_SUBSURFACE_ENABLE, 1, offOn);
		config.registerInt(RVARNAME_REALTIME_SUBSURFACE_SAMPLE_COUNT, 63, 3, SUBSURFACE_MAX_SAMPLES);

		config.registerOptions(RVARNAME_REALTIME_SHADOWS_ENABLE, 1, offOn);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_RESOLUTION_SCALE, 1.f, 0.05f, 8.f);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_LOCAL_TILE_WORLD_SIZE, 4.f, 0.1f, 1000.f);
		config.registerInt(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_CLIPMAP_LEVELS, 10, 1, 16);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_FIRST_LEVEL_EXTENT, 8.f, 0.1f, 10000.f);
		config.registerInt(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_TILES_PER_AXIS, 8, 4, 32);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_DEPTH_RANGE, 1000.f, 1.f, 1e6f);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_CONSTANT_BIAS, 0.02f, 0.f, 10.f);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_SLOPE_BIAS, 2.f, 0.f, 64.f);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_LOCAL_SLOPE_BIAS, 2.f, 0.f, 64.f);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_NORMAL_BIAS, 1.5f, 0.f, 16.f);
		config.registerInt(RVARNAME_REALTIME_SHADOWS_MAX_POOL_SLICES, 4, 1, SHADOW_MAX_POOL_SLICES);
		config.registerInt(RVARNAME_REALTIME_SHADOWS_CACHE_RETENTION_FRAMES, 60, 0, 1 << 20);
		config.registerInt(RVARNAME_REALTIME_SHADOWS_PAGE_UPDATE_BUDGET, 512, 0, SHADOW_MAX_POOL_PAGES);
		config.registerOptions(RVARNAME_REALTIME_SHADOWS_STAGGER_ENABLE, 1, offOn);
		config.registerFloat(RVARNAME_REALTIME_SHADOWS_STAGGER_DISTANCE_PER_FRAME, 16.f, 0.01f, 10000.f);
		config.registerInt(RVARNAME_REALTIME_SHADOWS_STAGGER_MAX_DELAY, 8, 0, 1000);
		config.registerOptions(RVARNAME_REALTIME_DEBUG_SHADOWS_LOG_STATS, 0, offOn);
		config.registerInt(RVARNAME_REALTIME_DEBUG_SHADOWS_LIGHT, -1, -1, 1 << 20);

		config.registerOptions(RVARNAME_REALTIME_DEBUG_MOTION_LOG_STATS, 0, offOn);
	}
}
