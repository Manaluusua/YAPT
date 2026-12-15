#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class RealtimeSceneResources;
	class RealtimeLightData;
	class ShadowViewManager;
	class ShadowAtlasStage;

	//shades the visibility target with the visible punctual lights into an HDR target: base color, metalness, roughness and
	//occlusion of the material, the mesh's interpolated normal, Lambert + GGX, plus a constant ambient and the material's emission.
	//In the LightCount debug view it writes a heat map of the lights reaching each pixel instead, in the ShadowTiles view the
	//requested level and the tile and page borders of a light's shadow tiles, in the ShadowAtlas view their backing, a hard shadow test
	//against the rendered pages and the pool with its pages' depths, in the ShadowFactor view the share of the light its shadows let through.
	//Shadow casting lights are sampled from their pages with 2x2 PCF and a normal offset
	class RealtimeLightingStage final : public RenderStage
	{
	public:

		enum RealtimeLightingStageConnection
		{
			REALTIMELIGHTING_STAGE_CONNECTION_COLOR, //RGBA16 float
			REALTIMELIGHTING_STAGE_CONNECTION_VISIBILITY, //input
			REALTIMELIGHTING_STAGE_CONNECTION_VISIBLE_LIGHTS, //input, CullingStage visible list over the light cull entries
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_REQUESTS, //input, ShadowRequestStage tile requests
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_HEADERS, //input, ShadowPoseStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_TABLES, //input, ShadowAtlasStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_META, //input, ShadowAtlasStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_VIEWS, //input, ShadowPoseStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_POSE_STATES, //input, ShadowPoseStage, the committed ones
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0 //input, + slice index: ShadowRasterStage, one per pool slice
		};

		static constexpr ResourceFormat ColorFormat = ResourceFormat::RGBA16_SFLOAT;

		RealtimeLightingStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, ShadowViewManager* shadowViews, const ShadowAtlasStage* shadowAtlas);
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
			uint32_t debugView;
			uint32_t debugShadowLight; //~0u: the first one
			uint32_t poolPageCount;
			float normalBias;
			uint32_t pad[2];
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		ShadowViewManager* m_shadowViews;
		const ShadowAtlasStage* m_shadowAtlas;
		IntVarHandle m_debugShadowLightVar;
		uint32_t m_sliceSlotCount;
		PostProcessGraphicsPassUtility m_pass;
		RenderNode* m_node;
		TextureHandle m_colorTarget;
		FloatVarHandle m_ambientVar;
		FloatVarHandle m_normalBiasVar;
		PushConstants m_pushConstants;
	};
}
