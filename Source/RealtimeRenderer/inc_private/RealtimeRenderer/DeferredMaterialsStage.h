#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/PipelineLayoutHelper.h>
#include <Renderer/Shared/Utility/PipelineStateDescriptionUtility.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/GrowableGraphBuffer.h>
#include <Gfx/RenderGraph/ComputeNode.h>

namespace YAPT
{
	class RealtimeSceneResources;

	//rasterizes the visible meshlets into a visibility target: x = instance index + 1 (0 = empty), y = primitive id (submesh
	//relative), zw = uv as float bits. Two phases following the culling's two phase occlusion: phase 1 clears and draws the
	//meshlets visible against the previous frame's depth, phase 2 draws the ones found visible against phase 1's depth.
	//Per phase a compute node turns the visible meshlet list into one indirect draw per meshlet.
	class DeferredMaterialsStage final : public RenderStage
	{
	public:

		enum DeferredMaterialsStageConnection
		{
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY, //after both phases
			DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH, //after both phases
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS, //input, CullingStage phase 1 visible list over the meshlet cull entries
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_ARGS, //input, its dispatch args
			DEFERREDMATERIALS_STAGE_CONNECTION_MESHLET_RECORDS, //input, MeshletCullEntriesStage records
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_PHASE2, //input, CullingStage phase 2 visible list
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_PHASE2_ARGS, //input, its dispatch args
			DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH_PHASE1 //the depth with phase 1 drawn
		};

		static constexpr ResourceFormat VisibilityFormat = ResourceFormat::RGBA32_UINT;
		static constexpr size_t PhaseCount = 2;

		DeferredMaterialsStage(RealtimeSceneResources* sceneResources);
		~DeferredMaterialsStage();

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

		//call before the pipeline's update every frame: the most visible meshlets drawn per phase, the visible lists' capacity
		void setDrawCapacity(uint32_t drawCapacity);

	private:

		struct BuildDrawsConstants
		{
			uint32_t drawCapacity;
			uint32_t pad[3];
		};

		//keep in sync with deferredMaterials.frag, only the CullPhase debug view's shader variant reads it
		struct DrawPhaseConstants
		{
			uint32_t phase;
			uint32_t pad[3];
		};

		enum ShaderVariant
		{
			SHADER_VARIANT_DEFAULT,
			SHADER_VARIANT_CULL_PHASE, //marks the phase 2 meshlets in the visibility target for the CullPhase debug view
			SHADER_VARIANT_COUNT
		};

		struct Variant
		{
			PipelineLayoutHelper layout;
			GraphicsPipelineStateDescHelper psoDescHelper;
			GraphicsPipelineStateHandle psos[PhaseCount] = {};
			DescriptorSetHandle descSets[PhaseCount] = {};
		};

		struct Phase
		{
			ComputeNode* buildDrawsNode = nullptr;
			RenderNode* renderNode = nullptr;
			PostProcessComputePassUtility buildDrawsPass;
			FixedSizeGpuBufferHelper<BuildDrawsConstants> buildDrawsConstants;
			FixedSizeGpuBufferHelper<DrawPhaseConstants> drawPhaseConstants;
			GrowableGraphBuffer drawArgs;
			BufferHandle drawCountBuffer = YAPT_NULL_HANDLE;
			uint64_t psoRenderPassSignature = 0;
		};

		void executeBuildDraws(size_t phase, const RenderGraphNodeExecutionContext& execContext);
		void execute(size_t phase, const RenderGraphNodeExecutionContext& execContext);
		void recreatePsos();
		void destroyPsos();
		bool havePsos() const;

		RealtimeSceneResources* m_sceneResources;
		Phase m_phases[PhaseCount];
		uint32_t m_drawCapacity;
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;

		TextureHandle m_visibilityTarget;
		TextureHandle m_depthTarget;

		Variant m_variants[SHADER_VARIANT_COUNT];
		ShaderVariant m_activeVariant;
	};
}
