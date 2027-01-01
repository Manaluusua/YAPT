#pragma once

#include <Gfx/GfxTypes.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class CRenderer;
	class RenderGraph;
	class Texture;

	//the brightness of the sky per direction, for sampleEnvironmentDirection in environmentImportance.hlsl. Built on the GPU when the environment changes
	class EnvironmentImportanceMap
	{
	public:

		EnvironmentImportanceMap();
		~EnvironmentImportanceMap();

		void initialize(CRenderer* renderer, RenderGraph* graph);
		void createNodes();
		//every node that reads the map needs a slot with this definition and a connection to it
		static RenderGraphNodeSlotDefinition getReaderSlotDefinition(ShaderStages shaderStages);
		void connectReader(RenderGraphNode* reader, size_t slot);
		void shutdown();
		void onRenderResolutionChanged(const RenderStage::RenderResolutionDependantResourcesData& data);
		//raytraceConstants: the buffer of raytraceCommonResources.hlsl, which has the environment
		void update(BufferViewHandle raytraceConstants);

		TextureViewHandle getView() const { return m_view; }

	private:

		enum Pass
		{
			PASS_FINE,
			PASS_COARSE,
			PASS_COUNT
		};

		void execute(Pass pass, const RenderGraphNodeExecutionContext& execContext);

		CRenderer* m_renderer;
		RenderGraph* m_graph;
		TextureVarHandle m_skyboxVar;
		PostProcessComputePassUtility m_passes[PASS_COUNT];
		ComputeNode* m_nodes[PASS_COUNT];
		TextureHandle m_texture;
		TextureViewHandle m_view;
		BufferViewHandle m_raytraceConstants;

		const Texture* m_builtEnvironment; //nullptr for the sky without a texture
		uint64_t m_builtUploadVersion;
		bool m_isBuilt;
		bool m_runs;
	};
}
