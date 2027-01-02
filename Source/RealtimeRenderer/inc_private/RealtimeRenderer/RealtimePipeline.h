#pragma once

#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <Renderer/Shared/RendererVariableHandles.h>

namespace YAPT
{
	class DeferredMaterialsStage;
	class VisibilityDebugResolveStage;
	class CopyTextureStage;
	class SwapChainStage;
	class InstanceCullEntriesStage;
	class CullingStage;
	class MeshletCullEntriesStage;
	class RealtimeLightData;
	class RealtimeLightingStage;
	class SubsurfaceScatteringStage;
	class LightingCompositeStage;
	class ReflectionStage;
	class RealtimeMotionStage;
	class RealtimeSurfaceStage;
	class RealtimeGIData;
	class GIEnvironmentStage;
	class GIReferenceStage;
	class WorldCacheStage;
	class ScreenProbeStage;
	class GIPixelStage;
	class GIDebugViewStage;
	class RealtimeLightCullEntriesStage;
	class RealtimeLightGridStage;
	class ShadowViewManager;
	class ShadowRequestStage;
	class ShadowPoseStage;
	class ShadowAtlasStage;
	class ShadowRasterStage;
	class RenderStage;

	class RealtimePipeline : public RenderPipelineBase
	{
	public:
		RealtimePipeline();
		virtual ~RealtimePipeline();
		virtual void initialize(const InitializeContext& cntx) final;
		virtual void shutdown() final;
		virtual JobHandle prepare(const PrepareContext& cntx) final;
		virtual JobHandle update(const UpdateContext& cntx) final;

	protected:
		virtual void createStages() override;
		virtual void connectStages() override;

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		ShadowViewManager* m_shadowViews;
		RealtimeGIData* m_giData;

		InstanceCullEntriesStage* m_instanceCullEntriesStage;
		CullingStage* m_instanceCullingStage;
		MeshletCullEntriesStage* m_meshletCullEntriesStage;
		CullingStage* m_meshletCullingStage;

		OptionsVarHandle m_frustumCullingVar;
		OptionsVarHandle m_meshletConeCullingVar;
		OptionsVarHandle m_occlusionCullingVar;
		DeferredMaterialsStage* m_deferredMaterialsStage;
		RealtimeLightCullEntriesStage* m_lightCullEntriesStage;
		CullingStage* m_lightCullingStage;
		RealtimeLightGridStage* m_lightGridStage;
		ShadowRequestStage* m_shadowRequestStage;
		ShadowPoseStage* m_shadowPoseStage;
		ShadowAtlasStage* m_shadowAtlasStage;
		ShadowRasterStage* m_shadowRasterStage;
		OptionsVarHandle m_lightCullingVar;
		RealtimeLightingStage* m_lightingStage;
		SubsurfaceScatteringStage* m_subsurfaceStage;
		OptionsVarHandle m_subsurfaceVar;
		LightingCompositeStage* m_compositeStage;
		ReflectionStage* m_reflectionStage;
		RenderStage* m_tonemapStage;
		RealtimeMotionStage* m_motionStage;
		RealtimeSurfaceStage* m_surfaceStage;
		GIEnvironmentStage* m_giEnvironmentStage;
		GIReferenceStage* m_giReferenceStage;
		WorldCacheStage* m_worldCacheStage;
		ScreenProbeStage* m_screenProbeStage;
		GIPixelStage* m_giPixelStage;
		GIDebugViewStage* m_giDebugViewStage;
		VisibilityDebugResolveStage* m_resolveStage;
	};
}
