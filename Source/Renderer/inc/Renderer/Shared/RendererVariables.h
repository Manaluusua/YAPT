#pragma once

//variables the renderer registers itself (CRenderer::initVariables), pipeline modules register their own
#define RVARNAME_RENDER_RESOLUTION "Generic.RenderResolution"
#define RVARNAME_SKYBOX "World.Skycube"
#define RVARNAME_ENV_INTENSITY_SCALE "World.EnvIntensityScale"

#define RVARNAME_ACCUMULATION_DISABLE "_DEBUG.Accumulation.Disable"
#define RVARNAME_ACCUMULATION_MAX_FRAMES "_DEBUG.Accumulation.MaxFrames"

//every CullingStage keeps culling with the view it had when this was turned on, occlusion culling stages also keep
//that view's depth pyramid and test the frozen view against it
#define RVARNAME_CULLING_FREEZE "_DEBUG.Culling.Freeze"
//every CullingStage periodically logs its visible count and bounds (OutputDebugString)
#define RVARNAME_CULLING_LOG_STATS "_DEBUG.Culling.LogStats"
//the depth pyramid mip debug views show
#define RVARNAME_CULLING_PYRAMID_MIP "_DEBUG.Culling.PyramidMip"
//starting capacity of the meshlet cull entries, grown when a frame needs more (MeshletCullEntriesStage)
#define RVARNAME_CULLING_MESHLET_ENTRY_BUDGET "Culling.MeshletEntryBudget"

//periodically logs the pose slots, their memory and how much was skinned (OutputDebugString)
#define RVARNAME_SKINNING_LOG_STATS "_DEBUG.Skinning.LogStats"

//how often a pose slot's acceleration structures are refitted to a new pose before they are rebuilt, 0 always rebuilds
#define RVARNAME_POSE_SLOTS_MAX_REFITS "RayTracing.PoseSlots.MaxRefits"
//triangles that are rebuilt per frame when refitted structures are due, at least one slot. The others wait and are refitted until then
#define RVARNAME_POSE_SLOTS_REBUILD_TRIANGLE_BUDGET "RayTracing.PoseSlots.RebuildTriangleBudget"

//GPU timers around every render graph node, sent to Tracy as GPU zones while a profiler is connected
#define RVARNAME_PROFILING_GPU_TIMERS "_DEBUG.Profiling.GpuTimers"

#define RVARNAME_TONEMAP_ENABLE "Tonemap.Enable"
#define RVARNAME_TONEMAP_TOE "Tonemap.Toe"
#define RVARNAME_TONEMAP_MID "Tonemap.Mid"
#define RVARNAME_TONEMAP_SHOULDER "Tonemap.Shoulder"
#define RVARNAME_TONEMAP_USE_AUTOEXPOSURE "Tonemap.UseAutoExposure"
#define RVARNAME_TONEMAP_MANUALEXPOSURE "Tonemap.ManualExposure"
#define RVARNAME_TONEMAP_EXPOSURE_COMPENSATION "Tonemap.ExposureCompensation"
#define RVARNAME_TONEMAP_EYE_ADAPT_SPEED "Tonemap.EyeAdaptationSpeed"
