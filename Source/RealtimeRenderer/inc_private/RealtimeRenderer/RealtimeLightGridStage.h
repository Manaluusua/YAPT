#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/GrowableGraphBuffer.h>
#include <Gfx/RenderGraph/ComputeNode.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;

	//divides the view frustum into froxels (screen tiles times exponential depth slices, realtime/lightGridTypes.h) and writes a bitmask
	//per froxel of the visible lights whose range and cone reach it. Not limited to the depth of the visible surfaces, so anything in
	//the view can look its lights up (realtime/lightGrid.hlsl)
	class RealtimeLightGridStage final : public RenderStage
	{
	public:

		enum RealtimeLightGridStageConnection
		{
			REALTIMELIGHTGRID_STAGE_CONNECTION_GRID,
			REALTIMELIGHTGRID_STAGE_CONNECTION_VISIBLE_LIGHTS //input, CullingStage visible list over the light cull entries
		};

		RealtimeLightGridStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData);
		~RealtimeLightGridStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		//keep in sync with lightGridCull.comp
		struct PushConstants
		{
			uint32_t lightCount;
			uint32_t cull;
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		ComputeNode* m_node;
		PostProcessComputePassUtility m_pass;
		GrowableGraphBuffer m_grid;
		OptionsVarHandle m_cullingVar;
		PushConstants m_pushConstants;
		uint32_t m_tilesX;
		uint32_t m_tilesY;
	};
}
