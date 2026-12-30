#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;
	class RealtimeGIData;

	//Realtime.GI.Mode REFERENCE: follows complete paths from every pixel and averages them over all frames since the last change
	class GIReferenceStage final : public RenderStage
	{
	public:

		enum GIReferenceStageConnection
		{
			GIREFERENCE_STAGE_CONNECTION_LIGHT, //output, light value per pixel. A single pixel in other modes, like the direction
			GIREFERENCE_STAGE_CONNECTION_DIRECTION, //output, see packGIDirection
			GIREFERENCE_STAGE_CONNECTION_VISIBILITY, //input
			GIREFERENCE_STAGE_CONNECTION_ENVIRONMENT //input, see GIEnvironmentStage
		};

		GIReferenceStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, RealtimeGIData* giData);
		~GIReferenceStage();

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

		bool isSelected() const;
		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		RealtimeGIData* m_giData;
		PostProcessComputePassUtility m_pass;
		ComputeNode* m_node;
		bool m_hasFullTextures;
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
	};
}
