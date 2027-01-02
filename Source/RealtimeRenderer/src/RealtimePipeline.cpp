#include <RealtimeRenderer/RealtimePipeline.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Renderer/Shared/CRenderer.h>
#include <RealtimeRenderer/DeferredMaterialsStage.h>
#include <RealtimeRenderer/VisibilityDebugResolveStage.h>
#include <Renderer/Shared/RenderPipeline/InstanceCullEntriesStage.h>
#include <Renderer/Shared/RenderPipeline/CullingStage.h>
#include <Renderer/Shared/RenderPipeline/MeshletCullEntriesStage.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeLightingStage.h>
#include <RealtimeRenderer/SubsurfaceScatteringStage.h>
#include <RealtimeRenderer/LightingCompositeStage.h>
#include <RealtimeRenderer/ReflectionStage.h>
#include <RealtimeRenderer/RealtimeMotionStage.h>
#include <RealtimeRenderer/RealtimeSurfaceStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/GIEnvironmentStage.h>
#include <RealtimeRenderer/GIReferenceStage.h>
#include <RealtimeRenderer/WorldCacheStage.h>
#include <RealtimeRenderer/ScreenProbeStage.h>
#include <RealtimeRenderer/GIPixelStage.h>
#include <RealtimeRenderer/GIDebugViewStage.h>
#include <RealtimeRenderer/RealtimeLightCullEntriesStage.h>
#include <RealtimeRenderer/RealtimeLightGridStage.h>
#include <RealtimeRenderer/ShadowViewManager.h>
#include <RealtimeRenderer/ShadowRequestStage.h>
#include <RealtimeRenderer/ShadowPoseStage.h>
#include <RealtimeRenderer/ShadowAtlasStage.h>
#include <RealtimeRenderer/ShadowRasterStage.h>
#include <Renderer/Shared/RenderPipeline/TonemapStage.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	RealtimePipeline::RealtimePipeline()
		:m_sceneResources(nullptr),
		m_lightData(nullptr),
		m_shadowViews(nullptr),
		m_giData(nullptr),
		m_instanceCullEntriesStage(nullptr),
		m_instanceCullingStage(nullptr),
		m_meshletCullEntriesStage(nullptr),
		m_meshletCullingStage(nullptr),
		m_deferredMaterialsStage(nullptr),
		m_lightCullEntriesStage(nullptr),
		m_lightCullingStage(nullptr),
		m_lightGridStage(nullptr),
		m_shadowRequestStage(nullptr),
		m_shadowPoseStage(nullptr),
		m_shadowAtlasStage(nullptr),
		m_shadowRasterStage(nullptr),
		m_lightingStage(nullptr),
		m_subsurfaceStage(nullptr),
		m_compositeStage(nullptr),
		m_reflectionStage(nullptr),
		m_tonemapStage(nullptr),
		m_motionStage(nullptr),
		m_surfaceStage(nullptr),
		m_giEnvironmentStage(nullptr),
		m_giReferenceStage(nullptr),
		m_worldCacheStage(nullptr),
		m_screenProbeStage(nullptr),
		m_giPixelStage(nullptr),
		m_giDebugViewStage(nullptr),
		m_resolveStage(nullptr)
	{

	}
	RealtimePipeline::~RealtimePipeline()
	{

	}

	void RealtimePipeline::initialize(const InitializeContext& cntx)
	{
		RenderPipelineBase::initialize(cntx);
	}

	void RealtimePipeline::shutdown()
	{
		RenderPipelineBase::shutdown();

		m_sceneResources->shutdown();
		delete m_sceneResources;
		m_sceneResources = nullptr;

		m_lightData->shutdown();
		delete m_lightData;
		m_lightData = nullptr;

		m_shadowViews->shutdown();
		delete m_shadowViews;
		m_shadowViews = nullptr;

		m_giData->shutdown();
		delete m_giData;
		m_giData = nullptr;
	}

	void RealtimePipeline::createStages()
	{
		m_sceneResources = new RealtimeSceneResources();
		m_sceneResources->init(m_renderer, m_pipelineLifetimeResources, m_renderer->getSceneGpuData()->getMaterialManager(), m_renderer->getSceneGpuData()->getMeshManager());
		m_lightData = new RealtimeLightData();
		m_lightData->init(m_renderer);
		m_shadowViews = new ShadowViewManager();
		m_shadowViews->init(m_renderer);
		m_giData = new RealtimeGIData();
		m_giData->init(m_renderer, m_pipelineLifetimeResources, m_sceneResources, m_lightData);

		CRendererConfiguration& config = m_renderer->getConcreteRendererConfiguration();
		m_frustumCullingVar = config.getOptionsVariable(RVARNAME_REALTIME_CULLING_FRUSTUM);
		m_meshletConeCullingVar = config.getOptionsVariable(RVARNAME_REALTIME_CULLING_MESHLET_CONE);
		m_occlusionCullingVar = config.getOptionsVariable(RVARNAME_REALTIME_CULLING_OCCLUSION);
		m_lightCullingVar = config.getOptionsVariable(RVARNAME_REALTIME_LIGHTS_CULLING);
		m_subsurfaceVar = config.getOptionsVariable(RVARNAME_REALTIME_SUBSURFACE_ENABLE);

		//instances are only frustum culled, rejecting every meshlet of an instance outside the view in one test.
		//the visible instances are expanded to their front facing meshlets, which are culled again
		const SceneInstanceData* instanceData = &m_sceneResources->getInstanceData();
		BindlessMeshManager* meshMngr = m_renderer->getSceneGpuData()->getMeshManager();
		m_instanceCullEntriesStage = createInstanceCullEntriesStage(instanceData, meshMngr);
		CullingStageDesc instanceCullingDesc = {};
		instanceCullingDesc.name = "Realtime Instance Culling";
		m_instanceCullingStage = createCullingStage(instanceCullingDesc);

		m_meshletCullEntriesStage = createMeshletCullEntriesStage(instanceData, meshMngr);
		CullingStageDesc meshletCullingDesc = {};
		meshletCullingDesc.name = "Realtime Meshlet Culling";
		meshletCullingDesc.boundsMask = CULL_MASK_RECEIVE_SHADOW;
		meshletCullingDesc.gpuEntryCount = true;
		meshletCullingDesc.occlusion = true;
		m_meshletCullingStage = createCullingStage(meshletCullingDesc);

		m_deferredMaterialsStage = new DeferredMaterialsStage(m_sceneResources);

		//point and spot lights against the frustum and the main view's finished depth pyramid
		m_lightCullEntriesStage = new RealtimeLightCullEntriesStage(m_lightData);
		CullingStageDesc lightCullingDesc = {};
		lightCullingDesc.name = "Realtime Light Culling";
		lightCullingDesc.externalPyramidSource = m_meshletCullingStage;
		m_lightCullingStage = createCullingStage(lightCullingDesc);
		m_lightGridStage = new RealtimeLightGridStage(m_sceneResources, m_lightData);
		m_shadowPoseStage = new ShadowPoseStage(m_shadowViews);
		m_shadowRequestStage = new ShadowRequestStage(m_sceneResources, m_lightData, m_shadowViews);
		m_shadowAtlasStage = new ShadowAtlasStage(m_sceneResources, m_shadowViews);
		m_shadowRasterStage = new ShadowRasterStage(m_sceneResources, m_shadowViews, m_shadowAtlasStage);
		m_lightingStage = new RealtimeLightingStage(m_sceneResources, m_lightData, m_shadowViews, m_shadowAtlasStage, m_giData);
		m_subsurfaceStage = new SubsurfaceScatteringStage(m_sceneResources);
		m_compositeStage = new LightingCompositeStage(m_sceneResources);
		m_reflectionStage = new ReflectionStage(m_sceneResources, m_giData);
		m_tonemapStage = createTonemapStage(false, ResourceFormat::RGBA8_SRGB);
		m_motionStage = new RealtimeMotionStage(m_sceneResources);
		m_surfaceStage = new RealtimeSurfaceStage(m_sceneResources, m_giData);
		m_giEnvironmentStage = new GIEnvironmentStage(m_giData);
		m_giReferenceStage = new GIReferenceStage(m_sceneResources, m_lightData, m_giData);
		m_worldCacheStage = new WorldCacheStage(m_sceneResources, m_lightData, m_giData);
		m_screenProbeStage = new ScreenProbeStage(m_sceneResources, m_lightData, m_giData);
		m_giPixelStage = new GIPixelStage(m_sceneResources, m_giData);
		m_giDebugViewStage = new GIDebugViewStage(m_sceneResources, m_giData);
		m_resolveStage = new VisibilityDebugResolveStage(m_sceneResources, m_meshletCullingStage, m_motionStage);

		addRenderStage(m_instanceCullEntriesStage);
		addRenderStage(m_instanceCullingStage);
		addRenderStage(m_meshletCullEntriesStage);
		addRenderStage(m_meshletCullingStage);
		addRenderStage(m_deferredMaterialsStage);
		addRenderStage(m_motionStage);
		addRenderStage(m_surfaceStage);
		addRenderStage(m_giEnvironmentStage);
		addRenderStage(m_giReferenceStage);
		addRenderStage(m_worldCacheStage);
		addRenderStage(m_screenProbeStage);
		addRenderStage(m_giPixelStage);
		addRenderStage(m_lightCullEntriesStage);
		addRenderStage(m_lightCullingStage);
		addRenderStage(m_lightGridStage);
		addRenderStage(m_shadowPoseStage);
		addRenderStage(m_shadowRequestStage);
		addRenderStage(m_shadowAtlasStage);
		addRenderStage(m_shadowRasterStage);
		addRenderStage(m_lightingStage);
		addRenderStage(m_subsurfaceStage);
		addRenderStage(m_compositeStage);
		addRenderStage(m_reflectionStage);
		addRenderStage(m_tonemapStage);
		addRenderStage(m_giDebugViewStage);
		addRenderStage(m_resolveStage);

		m_numberOfCommandBuffers = 1;
	}

	void RealtimePipeline::connectStages()
	{
		m_instanceCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_ENTRIES, m_instanceCullEntriesStage->getOutputConnection(InstanceCullEntriesStage::INSTANCECULLENTRIES_STAGE_CONNECTION_ENTRIES));

		m_meshletCullEntriesStage->setInputConnection(MeshletCullEntriesStage::MESHLETCULLENTRIES_STAGE_CONNECTION_VISIBLE_INSTANCES, m_instanceCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE1));
		m_meshletCullEntriesStage->setInputConnection(MeshletCullEntriesStage::MESHLETCULLENTRIES_STAGE_CONNECTION_VISIBLE_INSTANCES_ARGS, m_instanceCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE1_ARGS));

		m_meshletCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_ENTRIES, m_meshletCullEntriesStage->getOutputConnection(MeshletCullEntriesStage::MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRIES));
		m_meshletCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_ENTRY_COUNT, m_meshletCullEntriesStage->getOutputConnection(MeshletCullEntriesStage::MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRY_COUNT));
		m_meshletCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_ENTRY_ARGS, m_meshletCullEntriesStage->getOutputConnection(MeshletCullEntriesStage::MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRY_ARGS));
		m_deferredMaterialsStage->setInputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS, m_meshletCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE1));
		m_deferredMaterialsStage->setInputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_ARGS, m_meshletCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE1_ARGS));
		m_deferredMaterialsStage->setInputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_MESHLET_RECORDS, m_meshletCullEntriesStage->getOutputConnection(MeshletCullEntriesStage::MESHLETCULLENTRIES_STAGE_CONNECTION_RECORDS));
		m_deferredMaterialsStage->setInputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_PHASE2, m_meshletCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE2));
		m_deferredMaterialsStage->setInputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_PHASE2_ARGS, m_meshletCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE2_ARGS));
		m_meshletCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_DEPTH_AFTER_PHASE1, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH_PHASE1));

		m_lightCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_ENTRIES, m_lightCullEntriesStage->getOutputConnection(RealtimeLightCullEntriesStage::REALTIMELIGHTCULLENTRIES_STAGE_CONNECTION_ENTRIES));
		m_lightCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_EXTERNAL_DEPTH_PYRAMID, m_meshletCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_DEPTH_PYRAMID));
		m_lightGridStage->setInputConnection(RealtimeLightGridStage::REALTIMELIGHTGRID_STAGE_CONNECTION_VISIBLE_LIGHTS, m_lightCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE1));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_LIGHT_GRID, m_lightGridStage->getOutputConnection(RealtimeLightGridStage::REALTIMELIGHTGRID_STAGE_CONNECTION_GRID));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_VISIBLE_LIGHTS, m_lightCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE1));
		m_shadowRequestStage->setInputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_shadowRequestStage->setInputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_VISIBLE_LIGHTS, m_lightCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_VISIBLE_PHASE1));
		m_shadowRequestStage->setInputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_LIGHT_GRID, m_lightGridStage->getOutputConnection(RealtimeLightGridStage::REALTIMELIGHTGRID_STAGE_CONNECTION_GRID));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_REQUESTS, m_shadowRequestStage->getOutputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_TILE_REQUESTS));
		//the tile headers: pool maintenance, the lights' poses, read by the request marking, the allocation, switching to complete poses
		m_shadowPoseStage->setInputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_IN, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS_TO_REQUESTS));
		m_shadowPoseStage->setInputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_ALLOCATED, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS));
		m_shadowPoseStage->setInputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_TILE_SCRATCH, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_TILE_SCRATCH));
		m_shadowRequestStage->setInputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_SHADOW_VIEWS, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_VIEWS));
		m_shadowRequestStage->setInputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_POSE_STATES, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_POSE_STATES));
		m_shadowAtlasStage->setInputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_SHADOW_VIEWS, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_VIEWS));
		m_shadowRasterStage->setInputConnection(ShadowRasterStage::SHADOWRASTER_STAGE_CONNECTION_SHADOW_VIEWS, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_VIEWS));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_VIEWS, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_VIEWS));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_POSE_STATES, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_POSE_STATES_COMMITTED));
		m_shadowRequestStage->setInputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_TILE_HEADERS, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS_TO_REQUESTS));
		m_shadowAtlasStage->setInputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_TILE_HEADERS_FROM_REQUESTS, m_shadowRequestStage->getOutputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_TILE_HEADERS));
		m_shadowRequestStage->setInputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_ALLOC_STATE, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE_TO_REQUESTS));
		m_shadowAtlasStage->setInputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_ALLOC_STATE_FROM_REQUESTS, m_shadowRequestStage->getOutputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_ALLOC_STATE));
		m_shadowAtlasStage->setInputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_TILE_REQUESTS, m_shadowRequestStage->getOutputConnection(ShadowRequestStage::SHADOWREQUEST_STAGE_CONNECTION_TILE_REQUESTS));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_HEADERS, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_TABLES, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_PAGE_TABLES));
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_META, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_PAGE_META));
		//the pages handed out this frame are rendered into the pool slices, one raster node per slice
		m_shadowRasterStage->setInputConnection(ShadowRasterStage::SHADOWRASTER_STAGE_CONNECTION_TILE_HEADERS, m_shadowPoseStage->getOutputConnection(ShadowPoseStage::SHADOWPOSE_STAGE_CONNECTION_TILE_HEADERS));
		m_shadowRasterStage->setInputConnection(ShadowRasterStage::SHADOWRASTER_STAGE_CONNECTION_PAGE_TABLES, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_PAGE_TABLES));
		m_shadowRasterStage->setInputConnection(ShadowRasterStage::SHADOWRASTER_STAGE_CONNECTION_RENDER_LIST, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_RENDER_LIST));
		m_shadowRasterStage->setInputConnection(ShadowRasterStage::SHADOWRASTER_STAGE_CONNECTION_TILE_RENDER_MASKS, m_shadowAtlasStage->getOutputConnection(ShadowAtlasStage::SHADOWATLAS_STAGE_CONNECTION_TILE_RENDER_MASKS));
		for (uint32_t slice = 0; slice < m_shadowAtlasStage->getSliceCount(); ++slice)
		{
			m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0 + slice, m_shadowRasterStage->getOutputConnection(ShadowRasterStage::SHADOWRASTER_STAGE_CONNECTION_SLICE_0 + slice));
		}
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_giReferenceStage->setInputConnection(GIReferenceStage::GIREFERENCE_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_giReferenceStage->setInputConnection(GIReferenceStage::GIREFERENCE_STAGE_CONNECTION_ENVIRONMENT, m_giEnvironmentStage->getOutputConnection(GIEnvironmentStage::GIENVIRONMENT_STAGE_CONNECTION_AVERAGE));
		m_worldCacheStage->setInputConnection(WorldCacheStage::WORLDCACHE_STAGE_CONNECTION_ENVIRONMENT, m_giEnvironmentStage->getOutputConnection(GIEnvironmentStage::GIENVIRONMENT_STAGE_CONNECTION_AVERAGE));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_SURFACES, m_surfaceStage->getOutputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_CURRENT));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_PROBES, m_screenProbeStage->getOutputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_PROBES));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_PROBE_LIGHT, m_screenProbeStage->getOutputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_PIXEL_LIGHT));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_PROBE_LISTS, m_screenProbeStage->getOutputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_LISTS));
		m_screenProbeStage->setInputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_PREVIOUS_SURFACES, m_surfaceStage->getOutputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_PREVIOUS));
		m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_DISPLACEMENT, m_motionStage->getOutputConnection(RealtimeMotionStage::REALTIMEMOTION_STAGE_CONNECTION_DISPLACEMENT));
		m_screenProbeStage->setInputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_screenProbeStage->setInputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_SURFACES, m_surfaceStage->getOutputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_CURRENT));
		m_screenProbeStage->setInputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_DISPLACEMENT, m_motionStage->getOutputConnection(RealtimeMotionStage::REALTIMEMOTION_STAGE_CONNECTION_DISPLACEMENT));
		m_screenProbeStage->setInputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_ENVIRONMENT, m_giEnvironmentStage->getOutputConnection(GIEnvironmentStage::GIENVIRONMENT_STAGE_CONNECTION_AVERAGE));
		m_screenProbeStage->setInputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_UPDATED_CELLS, m_worldCacheStage->getOutputConnection(WorldCacheStage::WORLDCACHE_STAGE_CONNECTION_UPDATED + WorldCacheStage::CACHE_BUFFER_CELLS));
		//the cache: prepared, probes ask for cells, updated, read by the probes, read by pixels and then reflections, which ask for the next frame's
		//cells, finished
		for (uint32_t i = 0; i < WorldCacheStage::CACHE_BUFFER_COUNT; ++i)
		{
			m_screenProbeStage->setInputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_CACHE + i, m_worldCacheStage->getOutputConnection(WorldCacheStage::WORLDCACHE_STAGE_CONNECTION_PREPARED + i));
			m_worldCacheStage->setInputConnection(WorldCacheStage::WORLDCACHE_STAGE_CONNECTION_UPDATE_REQUESTED + i, m_screenProbeStage->getOutputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_REQUESTED_CACHE + i));
			m_giPixelStage->setInputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_CACHE + i, i == WorldCacheStage::CACHE_BUFFER_CELLS
				? m_screenProbeStage->getOutputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_READ_CELLS)
				: m_worldCacheStage->getOutputConnection(WorldCacheStage::WORLDCACHE_STAGE_CONNECTION_UPDATED + i));
			m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_CACHE + i, m_giPixelStage->getOutputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_REQUESTED_CACHE + i));
			m_worldCacheStage->setInputConnection(WorldCacheStage::WORLDCACHE_STAGE_CONNECTION_REQUESTED + i, m_reflectionStage->getOutputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_REQUESTED_CACHE + i));
		}
		//the graph is compiled again when the mode changes
		const bool usesPixelStage = m_giData->usesPixelStage();
		const RenderStageConnection giLight = usesPixelStage ? m_giPixelStage->getOutputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_LIGHT) : m_giReferenceStage->getOutputConnection(GIReferenceStage::GIREFERENCE_STAGE_CONNECTION_LIGHT);
		const RenderStageConnection giDirection = usesPixelStage ? m_giPixelStage->getOutputConnection(GIPixelStage::GIPIXEL_STAGE_CONNECTION_DIRECTION) : m_giReferenceStage->getOutputConnection(GIReferenceStage::GIREFERENCE_STAGE_CONNECTION_DIRECTION);
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_GI_LIGHT, giLight);
		m_lightingStage->setInputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_GI_DIRECTION, giDirection);
		m_giDebugViewStage->setInputConnection(GIDebugViewStage::GIDEBUGVIEW_STAGE_CONNECTION_LIGHT, giLight);
		m_giDebugViewStage->setInputConnection(GIDebugViewStage::GIDEBUGVIEW_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_giDebugViewStage->setInputConnection(GIDebugViewStage::GIDEBUGVIEW_STAGE_CONNECTION_CACHE_KEYS, m_worldCacheStage->getOutputConnection(WorldCacheStage::WORLDCACHE_STAGE_CONNECTION_FINISHED + WorldCacheStage::CACHE_BUFFER_KEYS));
		m_giDebugViewStage->setInputConnection(GIDebugViewStage::GIDEBUGVIEW_STAGE_CONNECTION_PROBES, m_screenProbeStage->getOutputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_PROBES));
		m_giDebugViewStage->setInputConnection(GIDebugViewStage::GIDEBUGVIEW_STAGE_CONNECTION_PROBE_REQUESTS, m_screenProbeStage->getOutputConnection(ScreenProbeStage::SCREENPROBE_STAGE_CONNECTION_REQUESTS));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_GI_DEBUG_COLOR, m_giDebugViewStage->getOutputConnection(GIDebugViewStage::GIDEBUGVIEW_STAGE_CONNECTION_COLOR));
		m_subsurfaceStage->setInputConnection(SubsurfaceScatteringStage::SUBSURFACESCATTERING_STAGE_CONNECTION_DIFFUSE, m_lightingStage->getOutputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_DIFFUSE));
		m_subsurfaceStage->setInputConnection(SubsurfaceScatteringStage::SUBSURFACESCATTERING_STAGE_CONNECTION_SHADING_INFO, m_lightingStage->getOutputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADING_INFO));
		m_subsurfaceStage->setInputConnection(SubsurfaceScatteringStage::SUBSURFACESCATTERING_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_compositeStage->setInputConnection(LightingCompositeStage::LIGHTINGCOMPOSITE_STAGE_CONNECTION_SCATTERED_DIFFUSE, m_subsurfaceStage->getOutputConnection(SubsurfaceScatteringStage::SUBSURFACESCATTERING_STAGE_CONNECTION_SCATTERED_DIFFUSE));
		m_compositeStage->setInputConnection(LightingCompositeStage::LIGHTINGCOMPOSITE_STAGE_CONNECTION_DIFFUSE, m_lightingStage->getOutputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_DIFFUSE));
		m_compositeStage->setInputConnection(LightingCompositeStage::LIGHTINGCOMPOSITE_STAGE_CONNECTION_SPECULAR, m_lightingStage->getOutputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SPECULAR));
		m_compositeStage->setInputConnection(LightingCompositeStage::LIGHTINGCOMPOSITE_STAGE_CONNECTION_SHADING_INFO, m_lightingStage->getOutputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADING_INFO));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_LIT_COLOR, m_compositeStage->getOutputConnection(LightingCompositeStage::LIGHTINGCOMPOSITE_STAGE_CONNECTION_COLOR));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_SHADING_INFO, m_lightingStage->getOutputConnection(RealtimeLightingStage::REALTIMELIGHTING_STAGE_CONNECTION_SHADING_INFO));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_SURFACES, m_surfaceStage->getOutputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_CURRENT));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_PREVIOUS_SURFACES, m_surfaceStage->getOutputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_PREVIOUS));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_DISPLACEMENT, m_motionStage->getOutputConnection(RealtimeMotionStage::REALTIMEMOTION_STAGE_CONNECTION_DISPLACEMENT));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_ENVIRONMENT, m_giEnvironmentStage->getOutputConnection(GIEnvironmentStage::GIENVIRONMENT_STAGE_CONNECTION_AVERAGE));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_FINE_ENVIRONMENT, m_giEnvironmentStage->getOutputConnection(GIEnvironmentStage::GIENVIRONMENT_STAGE_CONNECTION_FINE));
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_GI_LIGHT, giLight);
		m_reflectionStage->setInputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_GI_DIRECTION, giDirection);
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION, m_reflectionStage->getOutputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_REFLECTION));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION_RAY_LIGHT, m_reflectionStage->getOutputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_RAY_LIGHT));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_REFLECTION_HISTORY_VIEW, m_reflectionStage->getOutputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_HISTORY_VIEW));
		m_tonemapStage->setInputConnection(TonemapStage::TONEMAP_STAGE_CONNECTION_COLOR, m_reflectionStage->getOutputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_COLOR));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_LIT_COLOR, m_tonemapStage->getOutputConnection(TonemapStage::TONEMAP_STAGE_CONNECTION_COLOR));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_LIT_COLOR_HDR, m_reflectionStage->getOutputConnection(ReflectionStage::REFLECTION_STAGE_CONNECTION_COLOR));

		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_meshletCullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_DEPTH_FINAL, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_DEPTH_PYRAMID, m_meshletCullingStage->getOutputConnection(CullingStage::CULLING_STAGE_CONNECTION_DEPTH_PYRAMID));

		m_motionStage->setInputConnection(RealtimeMotionStage::REALTIMEMOTION_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_motionStage->setInputConnection(RealtimeMotionStage::REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_DISPLACEMENT, m_motionStage->getOutputConnection(RealtimeMotionStage::REALTIMEMOTION_STAGE_CONNECTION_DISPLACEMENT));
		m_surfaceStage->setInputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		m_surfaceStage->setInputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_DEPTH, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_PREVIOUS_SURFACES, m_surfaceStage->getOutputConnection(RealtimeSurfaceStage::REALTIMESURFACE_STAGE_CONNECTION_PREVIOUS));
		//what the previous frame left in the visibility history: read first, then overwritten with this frame
		m_motionStage->setInputConnection(RealtimeMotionStage::REALTIMEMOTION_STAGE_CONNECTION_VISIBILITY_HISTORY, m_resolveStage->getOutputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY_HISTORY));
		setOutput(NamedRenderPipelineTexture::FinalColor, m_resolveStage->getOutputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_COLOR));
	}

	JobHandle RealtimePipeline::prepare(const PrepareContext& cntx)
	{
		//whether anything changed is only known in update. Without changes nothing is built
		if (m_giData->getMode() != GI_MODE_OFF)
		{
			m_renderer->getSceneGpuData()->requestAccelerationStructures();
		}
		return RenderPipelineBase::prepare(cntx);
	}

	JobHandle RealtimePipeline::update(const UpdateContext& cntx)
	{
		m_sceneResources->update(uvec2((uint32_t)m_renderResolutionWidth, (uint32_t)m_renderResolutionHeight), m_surfaceStage->isUsed());
		m_lightData->update();
		JobHandle jobs[2] = { m_giData->update(*cntx.updateTasksPool), {} };

		const RenderView& view = m_renderer->getCurrentRenderView();
		m_shadowViews->update(view, uvec2((uint32_t)m_renderResolutionWidth, (uint32_t)m_renderResolutionHeight));
		m_shadowPoseStage->setCameraPosition(vec3(glm::inverse(view.getView())[3]));
		bool frustumCulling = m_frustumCullingVar.get() != 0;
		uint32_t instanceCount = m_sceneResources->getInstanceCount();
		uint32_t meshletCount = m_sceneResources->getMeshletCount();

		m_instanceCullEntriesStage->setInstanceCount(instanceCount);
		m_instanceCullingStage->setEntryCount(instanceCount);
		m_instanceCullingStage->setMainView(view.getViewProjectionEngine(), view.getViewProjectionRaster(), CULL_MASK_VISIBLE);
		m_instanceCullingStage->setFrustumCullingEnabled(frustumCulling);

		m_meshletCullEntriesStage->setCapacities(meshletCount, m_sceneResources->getMeshletChunkCount());
		m_meshletCullEntriesStage->setCameraPosition(vec3(glm::inverse(view.getView())[3]));
		m_meshletCullEntriesStage->setConeCullingEnabled(m_meshletConeCullingVar.get() != 0);
		m_meshletCullingStage->setEntryCount(m_meshletCullEntriesStage->getEntryCapacity());
		m_deferredMaterialsStage->setDrawCapacity(m_meshletCullEntriesStage->getEntryCapacity());
		m_meshletCullingStage->setMainView(view.getViewProjectionEngine(), view.getViewProjectionRaster(), CULL_MASK_VISIBLE);
		m_meshletCullingStage->setFrustumCullingEnabled(frustumCulling);
		m_meshletCullingStage->setOcclusionEnabled(m_occlusionCullingVar.get() != 0);

		bool lightCulling = m_lightCullingVar.get() != 0;
		m_lightCullingStage->setEntryCount(m_lightData->getLightCount());
		m_lightCullingStage->setMainView(view.getViewProjectionEngine(), view.getViewProjectionRaster(), CULL_MASK_VISIBLE);
		m_lightCullingStage->setFrustumCullingEnabled(lightCulling);
		m_lightCullingStage->setOcclusionEnabled(lightCulling);

		bool subsurface = m_subsurfaceVar.get() != 0;
		m_subsurfaceStage->setEnabled(subsurface);
		m_compositeStage->setSubsurfaceEnabled(subsurface);
		jobs[1] = RenderPipelineBase::update(cntx);
		return cntx.updateTasksPool->combineDependencies(jobs, countOf(jobs));
	}
}
