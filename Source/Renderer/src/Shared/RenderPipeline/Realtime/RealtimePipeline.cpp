#include <Renderer/Shared/RenderPipeline/Realtime/RealtimePipeline.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RenderPipeline/Realtime/DeferredMaterialsStage.h>
#include <Renderer/Shared/RenderPipeline/Realtime/VisibilityDebugResolveStage.h>

namespace YAPT
{
	RealtimePipeline::RealtimePipeline()
		:m_sceneResources(nullptr),
		m_deferredMaterialsStage(nullptr),
		m_resolveStage(nullptr)
	{

	}
	RealtimePipeline::~RealtimePipeline()
	{

	}

	void RealtimePipeline::initialize(const InitializeContext& cntx)
	{
		RenderPipelineBase::initialize(cntx);
	}

	void RealtimePipeline::shutdown()
	{
		RenderPipelineBase::shutdown();

		m_sceneResources->shutdown();
		delete m_sceneResources;
		m_sceneResources = nullptr;

	}

	void RealtimePipeline::createStages()
	{
		m_sceneResources = new RealtimeSceneResources();
		m_sceneResources->init(m_renderer, m_pipelineLifetimeResources, m_renderer->getSceneGpuData()->getMaterialManager(), m_renderer->getSceneGpuData()->getMeshManager());

		m_deferredMaterialsStage = new DeferredMaterialsStage(m_sceneResources);
		m_resolveStage = new VisibilityDebugResolveStage(m_sceneResources);

		addRenderStage(m_deferredMaterialsStage);
		addRenderStage(m_resolveStage);

		m_numberOfCommandBuffers = 1;
	}

	void RealtimePipeline::connectStages()
	{
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
	}

	void RealtimePipeline::afterRenderGraphCompiled()
	{
		RenderStageConnection conn = m_resolveStage->getOutputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_COLOR);
		RenderGraphResourceId resId = getRenderGraph()->getRenderGraphResourceIdUsedInSlot(conn.node->getSortedIndex(), conn.slot);
		//copy source for readback, sampled by the present pipeline
		getRenderGraph()->markExtraUsageFlagsForResource(resId, RESOURCE_USAGE_COPY_SOURCE | RESOURCE_USAGE_SAMPLED_TEXTURE);

		setNamedResourceMapping(NamedRenderPipelineTexture::FinalColor, conn.node->getSortedIndex(), conn.slot);
	}

	JobHandle RealtimePipeline::update(const UpdateContext& cntx)
	{
		m_sceneResources->update(uvec2((uint32_t)m_renderResolutionWidth, (uint32_t)m_renderResolutionHeight));
		return RenderPipelineBase::update(cntx);
	}
}
