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
	class RealtimeGIData;

	//shades the visibility target with the punctual lights of each pixel's froxel (RealtimeLightGridStage): the opaque base of the path tracer's material
	//evaluation (materials/materialEvaluation.hlsl), plus indirect light (RealtimeGIData) or a constant ambient, and the material's emission.
	//The diffuse lighting and the rest go to separate targets (realtime/shadingTargets.hlsl), LightingCompositeStage combines them.
	//In the LightCount debug view it writes a heat map of the lights reaching each pixel instead, in the FroxelLights view of the lights in
	//its froxel, in the ShadowTiles view the
	//requested level and the tile and page borders of a light's shadow tiles, in the ShadowAtlas view their backing, a hard shadow test
	//against the rendered pages and the pool with its pages' depths, in the ShadowFactor view the share of the light its shadows let through.
	//Shadow casting lights are sampled from their pages with 2x2 PCF and a normal offset
	class RealtimeLightingStage final : public RenderStage
	{
	public:

		enum RealtimeLightingStageConnection
		{
			REALTIMELIGHTING_STAGE_CONNECTION_DIFFUSE, //lighting without the albedo
			REALTIMELIGHTING_STAGE_CONNECTION_SPECULAR, //everything else, and the debug views' colors
			REALTIMELIGHTING_STAGE_CONNECTION_SHADING_INFO, //albedo, diffuse weight, subsurface id, normal, reflectance and roughness
			REALTIMELIGHTING_STAGE_CONNECTION_VISIBILITY, //input
			REALTIMELIGHTING_STAGE_CONNECTION_VISIBLE_LIGHTS, //input, CullingStage visible list over the light cull entries
			REALTIMELIGHTING_STAGE_CONNECTION_LIGHT_GRID, //input, RealtimeLightGridStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_REQUESTS, //input, ShadowRequestStage tile requests
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_HEADERS, //input, ShadowPoseStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_TABLES, //input, ShadowAtlasStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_META, //input, ShadowAtlasStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_VIEWS, //input, ShadowPoseStage
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_POSE_STATES, //input, ShadowPoseStage, the committed ones
			REALTIMELIGHTING_STAGE_CONNECTION_GI_LIGHT, //input, only read while global illumination is on
			REALTIMELIGHTING_STAGE_CONNECTION_GI_DIRECTION, //input, likewise
			REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0 //input, + slice index: ShadowRasterStage, one per pool slice
		};

		static constexpr ResourceFormat LightingFormat = ResourceFormat::RGBA16_SFLOAT;
		static constexpr ResourceFormat ShadingInfoFormat = ResourceFormat::RGBA32_UINT;

		RealtimeLightingStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, ShadowViewManager* shadowViews, const ShadowAtlasStage* shadowAtlas, RealtimeGIData* giData);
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

		static constexpr uint32_t TargetCount = 3;

		//keep in sync with realtimeLighting.frag
		struct PushConstants
		{
			uint32_t lightCount;
			float ambient;
			uint32_t debugView;
			uint32_t debugShadowLight; //~0u: the first one
			uint32_t poolPageCount;
			float normalBias;
			uint32_t reflectionsEnabled;
			float reflectionMaxRoughness;
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		RealtimeLightData* m_lightData;
		ShadowViewManager* m_shadowViews;
		const ShadowAtlasStage* m_shadowAtlas;
		RealtimeGIData* m_giData;
		IntVarHandle m_debugShadowLightVar;
		uint32_t m_sliceSlotCount;
		PostProcessGraphicsPassUtility m_pass;
		RenderNode* m_node;
		TextureHandle m_targets[TargetCount];
		FloatVarHandle m_ambientVar;
		FloatVarHandle m_normalBiasVar;
		OptionsVarHandle m_screenTraceVar;
		FloatVarHandle m_reflectionMaxRoughnessVar;
		PushConstants m_pushConstants;
	};
}
