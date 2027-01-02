#pragma once

#define RVARNAME_REALTIME_DEBUG_VIEW "Realtime.DebugView"
//Realtime.DebugView option indices, keep in sync with RealtimeVariables.cpp and realtimeCommon.hlsl
#define REALTIME_DEBUG_VIEW_OPTION_LIT 0
#define REALTIME_DEBUG_VIEW_OPTION_CULL_PHASE 5
#define REALTIME_DEBUG_VIEW_OPTION_LIGHT_COUNT 6
#define REALTIME_DEBUG_VIEW_OPTION_SHADOW_TILES 7
#define REALTIME_DEBUG_VIEW_OPTION_SHADOW_ATLAS 8
#define REALTIME_DEBUG_VIEW_OPTION_SHADOW_FACTOR 9
#define REALTIME_DEBUG_VIEW_OPTION_DIFFUSE_LIGHTING 10
#define REALTIME_DEBUG_VIEW_OPTION_SPECULAR 11
#define REALTIME_DEBUG_VIEW_OPTION_SUBSURFACE_RADIUS 12
#define REALTIME_DEBUG_VIEW_OPTION_FROXEL_LIGHTS 13
#define REALTIME_DEBUG_VIEW_OPTION_POSE_SLOTS 14
#define REALTIME_DEBUG_VIEW_OPTION_MOTION 15
#define REALTIME_DEBUG_VIEW_OPTION_REPROJECTION 16
#define REALTIME_DEBUG_VIEW_OPTION_GI_INDIRECT 17
#define REALTIME_DEBUG_VIEW_OPTION_GI_CELLS 18
#define REALTIME_DEBUG_VIEW_OPTION_GI_PROBES 19
#define REALTIME_DEBUG_VIEW_OPTION_GI_UPDATES 20
#define REALTIME_DEBUG_VIEW_OPTION_REFLECTIONS 21
#define REALTIME_DEBUG_VIEW_OPTION_REFLECTION_RAYS 22
#define REALTIME_DEBUG_VIEW_OPTION_REFLECTION_HISTORY 23
#define RVARNAME_REALTIME_CULLING_FRUSTUM "Realtime.Culling.Frustum"
#define RVARNAME_REALTIME_CULLING_MESHLET_CONE "Realtime.Culling.MeshletCone"
#define RVARNAME_REALTIME_CULLING_OCCLUSION "Realtime.Culling.Occlusion"
//point and spot lights culled against the frustum and the depth pyramid of the view, directional lights are always visible
#define RVARNAME_REALTIME_LIGHTS_CULLING "Realtime.Lights.Culling"
//visible lights culled per froxel of the view, off puts every visible light into every froxel
#define RVARNAME_REALTIME_LIGHTS_FROXEL_CULLING "Realtime.Lights.FroxelCulling"
//point and spot light range: the distance where the light's irradiance falls below this
#define RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF "Realtime.Lights.LuminanceCutoff"
#define RVARNAME_REALTIME_SHADOWS_ENABLE "Realtime.Shadows.Enable"
//shadow texels per screen pixel along each axis, the resolution receivers request their shadow tiles at
#define RVARNAME_REALTIME_SHADOWS_RESOLUTION_SCALE "Realtime.Shadows.ResolutionScale"
//point and spot lights get one tile per this many world units of their view's side at their range
#define RVARNAME_REALTIME_SHADOWS_LOCAL_TILE_WORLD_SIZE "Realtime.Shadows.Local.TileWorldSize"
#define RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_CLIPMAP_LEVELS "Realtime.Shadows.Directional.ClipmapLevels"
//side of the finest clipmap level in world units, every level doubles it
#define RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_FIRST_LEVEL_EXTENT "Realtime.Shadows.Directional.FirstLevelExtent"
#define RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_TILES_PER_AXIS "Realtime.Shadows.Directional.TilesPerAxis"
//world units along the sun's direction its shadow depths cover, centered on the world origin. Casters farther toward the sun clamp to
//the nearest depth
#define RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_DEPTH_RANGE "Realtime.Shadows.Directional.DepthRange"
//casters are pushed this many world units away from the light when rendered into the pages
#define RVARNAME_REALTIME_SHADOWS_CONSTANT_BIAS "Realtime.Shadows.ConstantBias"
//slope scaled depth bias of the page rendering, for directional and for point and spot lights
#define RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_SLOPE_BIAS "Realtime.Shadows.Directional.SlopeBias"
#define RVARNAME_REALTIME_SHADOWS_LOCAL_SLOPE_BIAS "Realtime.Shadows.Local.SlopeBias"
//receivers look their shadow up this many shadow texels (of their tile's level) along their normal
#define RVARNAME_REALTIME_SHADOWS_NORMAL_BIAS "Realtime.Shadows.NormalBias"
//the page pool grows a slice (SHADOW_POOL_SLICE_PAGES pages, a 4096^2 depth texture) at a time up to this many
#define RVARNAME_REALTIME_SHADOWS_MAX_POOL_SLICES "Realtime.Shadows.MaxPoolSlices"
//when the pool runs low, tiles not requested for this many frames give their pages back
#define RVARNAME_REALTIME_SHADOWS_CACHE_RETENTION_FRAMES "Realtime.Shadows.CacheRetentionFrames"
//most shadow pages rendered per frame, 0: no limit. Pages where nothing can be sampled yet go first, then by distance and waiting time
#define RVARNAME_REALTIME_SHADOWS_PAGE_UPDATE_BUDGET "Realtime.Shadows.PageUpdateBudget"
//pages that casters changed wait a frame per DistancePerFrame world units between the camera and their nearest receiver, at most MaxDelay
#define RVARNAME_REALTIME_SHADOWS_STAGGER_ENABLE "Realtime.Shadows.Stagger.Enable"
#define RVARNAME_REALTIME_SHADOWS_STAGGER_DISTANCE_PER_FRAME "Realtime.Shadows.Stagger.DistancePerFrame"
#define RVARNAME_REALTIME_SHADOWS_STAGGER_MAX_DELAY "Realtime.Shadows.Stagger.MaxDelay"
#define RVARNAME_REALTIME_DEBUG_SHADOWS_LOG_STATS "_DEBUG.Shadows.LogStats"
//index of the light the ShadowTiles and ShadowAtlas debug views show, -1 for the first visible shadow caster reaching the pixel
#define RVARNAME_REALTIME_DEBUG_SHADOWS_LIGHT "_DEBUG.Shadows.Light"
//logs the frames in which nothing from the previous one could be used, and why
#define RVARNAME_REALTIME_DEBUG_MOTION_LOG_STATS "_DEBUG.Motion.LogStats"
//indirect light, and the direct light of emissive meshes and the environment. Options: GI_MODE_* in realtime/gi/giTypes.h
#define RVARNAME_REALTIME_GI_MODE "Realtime.GI.Mode"
//frames without a change until the indirect light is finished and costs nothing anymore
#define RVARNAME_REALTIME_GI_SETTLE_FRAMES "Realtime.GI.SettleFrames"
//size of the world cache's cells relative to their distance from the camera, it is rounded down to a power of two
#define RVARNAME_REALTIME_GI_CACHE_CELL_SCALE "Realtime.GI.Cache.CellScale"
//most cells of the world cache updated per frame, 0: no limit. New cells go first, then the ones that waited longest
#define RVARNAME_REALTIME_GI_CACHE_UPDATE_BUDGET "Realtime.GI.Cache.UpdateBudget"
//pixels between two screen probes, along each axis. AUTO: 8, and 16 from 1400 rows on
#define RVARNAME_REALTIME_GI_PROBES_SPACING "Realtime.GI.Probes.Spacing"
//pixels per side of the areas that get one probe before the others get more, 1 to 8 probes per side
#define RVARNAME_REALTIME_GI_PROBES_AREA_SIZE "Realtime.GI.Probes.AreaSize"
//most screen probes updated per frame, 0: no limit, otherwise at least 64. New ones go first, then the ones that waited longest
#define RVARNAME_REALTIME_GI_PROBES_UPDATE_BUDGET "Realtime.GI.Probes.UpdateBudget"
//logs what the world cache did, every 30 frames
#define RVARNAME_REALTIME_DEBUG_GI_LOG_STATS "_DEBUG.GI.LogStats"
//paths per pixel and frame in the mode REFERENCE
#define RVARNAME_REALTIME_DEBUG_GI_REFERENCE_PATHS "_DEBUG.GI.ReferencePaths"
//what the rays of REFERENCE see where they hit nothing: the environment map, or the average that the faster modes use
#define RVARNAME_REALTIME_DEBUG_GI_REFERENCE_ENVIRONMENT "_DEBUG.GI.ReferenceEnvironment"
//reflections that follow from roughness and viewing angle, smooth surfaces show what is on the screen
#define RVARNAME_REALTIME_REFLECTIONS_SCREEN_TRACE "Realtime.Reflections.ScreenTrace"
//The same with ray tracing, for what the screen doesn't show. Without ScreenTrace for everything. Needs global illumination, whose world cache has
//the light
#define RVARNAME_REALTIME_REFLECTIONS_RAY_TRACING "Realtime.Reflections.RayTracing"
//from this roughness on surfaces only reflect the indirect light. The reflections fade over the last fifth before it
#define RVARNAME_REALTIME_REFLECTIONS_MAX_ROUGHNESS "Realtime.Reflections.MaxRoughness"
//One ray per pixel, or per 2x2 pixels (Half)
#define RVARNAME_REALTIME_REFLECTIONS_RESOLUTION "Realtime.Reflections.Resolution"
//How far behind a visible surface a ray still hits it, relative to the surface's distance from the camera. Without effect while rays that go behind
//a surface are ray traced
#define RVARNAME_REALTIME_REFLECTIONS_THICKNESS "Realtime.Reflections.Thickness"
//logs how the rays ended, every 30 frames
#define RVARNAME_REALTIME_DEBUG_REFLECTIONS_LOG_STATS "_DEBUG.Reflections.LogStats"
//OFF: pixels only show the ray of their own block
#define RVARNAME_REALTIME_DEBUG_REFLECTIONS_REUSE_RAYS "_DEBUG.Reflections.ReuseRays"
//Where pixels look for the light of previous frames. REFLECTED: where the reflected point was, SURFACE: where the reflecting surface was,
//OFF: nowhere, every frame is shown on its own. Options: REFLECTION_HISTORY_* in realtime/reflections/reflectionTypes.h
#define RVARNAME_REALTIME_DEBUG_REFLECTIONS_HISTORY "_DEBUG.Reflections.History"
//constant ambient light, scaled by the material's occlusion. With global illumination only the color of the sky without an environment
#define RVARNAME_REALTIME_LIGHTING_AMBIENT "Realtime.Lighting.Ambient"
//screen space subsurface scattering, off shades the subsurface share as plain diffuse
#define RVARNAME_REALTIME_SUBSURFACE_ENABLE "Realtime.Subsurface.Enable"
//most samples per blur pass, the center included. Kernels covering fewer pixels take fewer
#define RVARNAME_REALTIME_SUBSURFACE_SAMPLE_COUNT "Realtime.Subsurface.SampleCount"

namespace YAPT
{
	class CRendererConfiguration;
	void registerRealtimeVariables(CRendererConfiguration& config);
}
