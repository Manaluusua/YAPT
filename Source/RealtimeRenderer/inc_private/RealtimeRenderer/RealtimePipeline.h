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

	class RealtimePipeline : public RenderPipelineBase
	{
	public:
		RealtimePipeline();
		virtual ~RealtimePipeline();
		virtual void initialize(const InitializeContext& cntx) final;
		virtual void shutdown() final;
		virtual JobHandle update(const UpdateContext& cntx) final;

	protected:
		virtual void createStages() override;
		virtual void connectStages() override;

		RealtimeSceneResources* m_sceneResources;

		InstanceCullEntriesStage* m_instanceCullEntriesStage;
		CullingStage* m_instanceCullingStage;
		MeshletCullEntriesStage* m_meshletCullEntriesStage;
		CullingStage* m_meshletCullingStage;

		OptionsVarHandle m_frustumCullingVar;
		OptionsVarHandle m_meshletConeCullingVar;
		OptionsVarHandle m_occlusionCullingVar;
		DeferredMaterialsStage* m_deferredMaterialsStage;
		VisibilityDebugResolveStage* m_resolveStage;
	};
}
