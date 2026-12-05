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
	//relative), zw = uv as float bits. A compute node turns the visible meshlet list into one indirect draw per meshlet.
	class DeferredMaterialsStage final : public RenderStage
	{
	public:

		enum DeferredMaterialsStageConnection
		{
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY,
			DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH,
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS, //input, CullingStage visible list over the meshlet cull entries
			DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_ARGS, //input, its dispatch args
			DEFERREDMATERIALS_STAGE_CONNECTION_MESHLET_RECORDS //input, MeshletCullEntriesStage records
		};

		static constexpr ResourceFormat VisibilityFormat = ResourceFormat::RGBA32_UINT;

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

		//call before the pipeline's update every frame: the most visible meshlets drawn, the visible list's capacity
		void setDrawCapacity(uint32_t drawCapacity);

	private:

		struct BuildDrawsConstants
		{
			uint32_t drawCapacity;
			uint32_t pad[3];
		};

		void executeBuildDraws(const RenderGraphNodeExecutionContext& execContext);
		void execute(const RenderGraphNodeExecutionContext& execContext);
		void recreatePso();
		void destroyPso();

		RealtimeSceneResources* m_sceneResources;
		ComputeNode* m_buildDrawsNode;
		RenderNode* m_renderNode;

		PostProcessComputePassUtility m_buildDrawsPass;
		FixedSizeGpuBufferHelper<BuildDrawsConstants> m_buildDrawsConstants;
		GrowableGraphBuffer m_drawArgs;
		GrowableGraphBuffer m_drawInstances;
		uint32_t m_drawCapacity;
		BufferViewHandle m_drawInstancesView;
		BufferHandle m_drawCountBuffer;

		TextureHandle m_visibilityTarget;
		TextureHandle m_depthTarget;

		PipelineLayoutHelper m_layout;
		GraphicsPipelineStateDescHelper m_psoDescHelper;
		GraphicsPipelineStateHandle m_pso;
		DescriptorSetHandle m_descSet;

		VertexInputAttribute m_instanceAttribute;
		VertexBufferDefinition m_instanceBufferDefinition;

		uint64_t m_psoRenderPassSignature;
	};
}
