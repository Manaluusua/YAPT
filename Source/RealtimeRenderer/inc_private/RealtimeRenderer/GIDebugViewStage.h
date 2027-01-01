#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeGIData;

	//draws the debug views of global illumination, which VisibilityDebugResolveStage shows without tonemapping
	class GIDebugViewStage final : public RenderStage
	{
	public:

		enum GIDebugViewStageConnection
		{
			GIDEBUGVIEW_STAGE_CONNECTION_COLOR, //output, a single pixel in other views
			GIDEBUGVIEW_STAGE_CONNECTION_LIGHT, //input
			GIDEBUGVIEW_STAGE_CONNECTION_VISIBILITY, //input
			GIDEBUGVIEW_STAGE_CONNECTION_CACHE_KEYS, //input, WorldCacheStage::CACHE_BUFFER_KEYS
			GIDEBUGVIEW_STAGE_CONNECTION_PROBES, //input, SCREENPROBE_STAGE_CONNECTION_PROBES
			GIDEBUGVIEW_STAGE_CONNECTION_PROBE_REQUESTS //input, SCREENPROBE_STAGE_CONNECTION_REQUESTS
		};

		GIDebugViewStage(RealtimeSceneResources* sceneResources, RealtimeGIData* giData);
		~GIDebugViewStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual bool needsRecompile() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override {};
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		//nullptr for other views
		PostProcessComputePassUtility* getSelectedPass();
		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeGIData* m_giData;
		OptionsVarHandle m_debugViewVar;
		PostProcessComputePassUtility m_lightPass;
		PostProcessComputePassUtility m_cellsPass;
		PostProcessComputePassUtility m_probesPass;
		PostProcessComputePassUtility m_updatesPass;
		ComputeNode* m_node;
		bool m_hasFullTexture;
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
	};
}
