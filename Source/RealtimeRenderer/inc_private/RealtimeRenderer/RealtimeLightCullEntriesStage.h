#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/GrowableGraphBuffer.h>
#include <Gfx/RenderGraph/ComputeNode.h>

namespace YAPT
{
	class RealtimeLightData;

	//writes one CullEntryGPU per light of RealtimeLightData, payload = light index: the bounds of a point light's range sphere,
	//of a spot light's cone, unbounded for directional lights so that they always pass
	class RealtimeLightCullEntriesStage final : public RenderStage
	{
	public:

		enum RealtimeLightCullEntriesStageConnection
		{
			REALTIMELIGHTCULLENTRIES_STAGE_CONNECTION_ENTRIES
		};

		RealtimeLightCullEntriesStage(RealtimeLightData* lightData);
		~RealtimeLightCullEntriesStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		//keep in sync with lightCullEntries.comp
		struct PushConstants
		{
			uint32_t lightCount;
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeLightData* m_lightData;
		ComputeNode* m_node;
		PostProcessComputePassUtility m_pass;
		GrowableGraphBuffer m_entries;
		uint32_t m_lightCount;
	};
}
