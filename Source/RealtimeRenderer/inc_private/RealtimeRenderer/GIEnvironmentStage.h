#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeGIData;
	class Texture;

	//averages the environment map to a few directions, so that no single ray meets a tiny part of it that is much brighter than the rest.
	//Runs once per texture, in every mode of global illumination
	class GIEnvironmentStage final : public RenderStage
	{
	public:

		enum GIEnvironmentStageConnection
		{
			GIENVIRONMENT_STAGE_CONNECTION_AVERAGE, //output, see giAveragedEnvironment. A single pixel in GI_MODE_OFF
			GIENVIRONMENT_STAGE_CONNECTION_FINE //output, the same with GI_ENVIRONMENT_FINE_SIZE
		};

		explicit GIEnvironmentStage(RealtimeGIData* giData);
		~GIEnvironmentStage();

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

		//from the map to GI_ENVIRONMENT_FINE_SIZE, from there to GI_ENVIRONMENT_SIZE
		enum Pass
		{
			PASS_FINE,
			PASS_AVERAGE,
			PASS_COUNT
		};

		bool isSelected() const;
		void execute(Pass pass, const RenderGraphNodeExecutionContext& execContext);

		RealtimeGIData* m_giData;
		PostProcessComputePassUtility m_passes[PASS_COUNT];
		ComputeNode* m_nodes[PASS_COUNT];
		const Texture* m_averagedEnvironment; //what the textures have, nullptr for nothing
		uint64_t m_averagedVersion;
		bool m_hasFullTextures;
		bool m_runs;
	};
}
