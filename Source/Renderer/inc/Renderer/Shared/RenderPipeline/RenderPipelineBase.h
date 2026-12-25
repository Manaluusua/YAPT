#ifndef YAPT_SHARED_RENDERPIPELINEBASE_H
#define YAPT_SHARED_RENDERPIPELINEBASE_H

#include <Renderer/RenderPipeline.h>
#include <Renderer/CommonDefines.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Common/CommonUtilities.h>
#include <Common/Vector.h>

namespace YAPT
{
	class RenderResourcesPool;
	class RenderStage;
	struct RenderStageConnection;
	class RenderPipelineBase : public RenderPipeline
	{
	public:
		YAPT_NOCOPY(RenderPipelineBase);

		RENDERER_MODULE_INTERFACE RenderPipelineBase();
		RENDERER_MODULE_INTERFACE virtual ~RenderPipelineBase();

		RENDERER_MODULE_INTERFACE virtual void initialize(const InitializeContext& cntx) override;
		RENDERER_MODULE_INTERFACE virtual void shutdown() override;
		RENDERER_MODULE_INTERFACE virtual JobHandle prepare(const PrepareContext& cntx) override;
		RENDERER_MODULE_INTERFACE virtual JobHandle update(const UpdateContext& cntx) override;
		RENDERER_MODULE_INTERFACE virtual void prepareExecute(const ExecuteContext& cntx) override;
		RENDERER_MODULE_INTERFACE virtual void execute(const ExecuteContext& cntx, ExecuteOutput& output) override;
		RENDERER_MODULE_INTERFACE virtual void afterSubmit() override;

		RENDERER_MODULE_INTERFACE virtual TextureHandle getNamedResource(NamedRenderPipelineTexture tex) override;
		RENDERER_MODULE_INTERFACE virtual BufferHandle getNamedResource(NamedRenderPipelineBuffer buff) override;

		RenderGraph* getRenderGraph() { return m_graph; }
		GfxApiHandle getGfxApiHandle() const { return m_gfxHandle; }

	protected:

		RENDERER_MODULE_INTERFACE void setNamedResourceMapping(NamedRenderPipelineTexture tex, size_t nodeIndex, size_t slotIndex);
		RENDERER_MODULE_INTERFACE void setNamedResourceMapping(NamedRenderPipelineBuffer buff, size_t nodeIndex, size_t slotIndex);

		RENDERER_MODULE_INTERFACE void addRenderStage(RenderStage* stage);
		//from connectStages: the connection's contents are kept after the graph and exposed as the named resource
		RENDERER_MODULE_INTERFACE void setOutput(NamedRenderPipelineTexture tex, const RenderStageConnection& connection);

		virtual void createStages() = 0;
		virtual void connectStages() = 0;
		virtual void afterRenderGraphCompiled() {}

		RENDERER_MODULE_INTERFACE bool anyStageNeedsRecompile();
		RENDERER_MODULE_INTERFACE void compileRenderGraph();

		RenderGraph* m_graph;
		CRenderer* m_renderer;
		GfxApiHandle m_gfxHandle;
		//only the present pipeline has a swapchain
		SwapChainHandle m_swapChain;
		
		size_t m_renderResolutionWidth;
		size_t m_renderResolutionHeight;

		RenderResourcesPool* m_renderResolutionDependantResources;
		RenderResourcesPool* m_renderGraphLifetimeResources;
		RenderResourcesPool* m_pipelineLifetimeResources;

		size_t m_numberOfCommandBuffers;

		bool m_firstPrepareAfterInit;
		bool m_resolutionDependantResourcesNeedRebind;

	private:
		struct NamedTextureMapping
		{
			NamedRenderPipelineTexture namedTexture;
			size_t nodeIndex;
			size_t slotIndex;
		};

		struct NamedBufferMapping
		{
			NamedRenderPipelineBuffer namedBuffer;
			size_t nodeIndex;
			size_t slotIndex;
		};

		Vector<RenderStage*> m_stages;
		Vector<JobHandle> m_jobsToWait;
		Vector<NamedTextureMapping> m_namedTextureMappings;
		Vector<NamedBufferMapping> m_namedBufferMappings;

		struct DeclaredOutput
		{
			NamedRenderPipelineTexture namedTexture;
			RenderGraphNode* node;
			size_t slot;
		};
		Vector<DeclaredOutput, 1> m_declaredOutputs;

	};
}
#endif