#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;

	//shades the visibility target with the punctual lights into an HDR target: base color, metalness, roughness and occlusion of
	//the material, the mesh's interpolated normal, Lambert + GGX, plus a constant ambient and the material's emission
	class RealtimeLightingStage final : public RenderStage
	{
	public:

		enum RealtimeLightingStageConnection
		{
			REALTIMELIGHTING_STAGE_CONNECTION_COLOR, //RGBA16 float
			REALTIMELIGHTING_STAGE_CONNECTION_VISIBILITY //input
		};

		static constexpr ResourceFormat ColorFormat = ResourceFormat::RGBA16_SFLOAT;

		RealtimeLightingStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData);
		~RealtimeLightingStage();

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

		//keep in sync with realtimeLighting.frag
		struct PushConstants
		{
			uint32_t lightCount;
			float ambient;
			uint32_t pad[2];
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		PostProcessGraphicsPassUtility m_pass;
		RenderNode* m_node;
		TextureHandle m_colorTarget;
		FloatVarHandle m_ambientVar;
		PushConstants m_pushConstants;
	};
}
