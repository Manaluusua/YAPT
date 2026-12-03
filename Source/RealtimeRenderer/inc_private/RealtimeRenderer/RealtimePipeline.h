#pragma once

#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>

namespace YAPT
{
	class DeferredMaterialsStage;
	class VisibilityDebugResolveStage;
	class CopyTextureStage;
	class SwapChainStage;
	class InstanceCullEntriesStage;
	class CullingStage;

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

		InstanceCullEntriesStage* m_cullEntriesStage;
		CullingStage* m_cullingStage;
		DeferredMaterialsStage* m_deferredMaterialsStage;
		VisibilityDebugResolveStage* m_resolveStage;
	};
}
