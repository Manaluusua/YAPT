#include <RealtimeRenderer/RealtimePipeline.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Renderer/Shared/CRenderer.h>
#include <RealtimeRenderer/DeferredMaterialsStage.h>
#include <RealtimeRenderer/VisibilityDebugResolveStage.h>
#include <Renderer/Shared/RenderPipeline/InstanceCullEntriesStage.h>
#include <Renderer/Shared/RenderPipeline/CullingStage.h>

namespace YAPT
{
	RealtimePipeline::RealtimePipeline()
		:m_sceneResources(nullptr),
		m_cullEntriesStage(nullptr),
		m_cullingStage(nullptr),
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

		m_cullEntriesStage = createInstanceCullEntriesStage(&m_sceneResources->getInstanceData(), m_renderer->getSceneGpuData()->getMeshManager());
		CullingStageDesc cullingDesc;
		cullingDesc.name = "Realtime Culling";
		cullingDesc.boundsMask = CULL_MASK_RECEIVE_SHADOW;
		m_cullingStage = createCullingStage(cullingDesc);

		m_deferredMaterialsStage = new DeferredMaterialsStage(m_sceneResources);
		m_resolveStage = new VisibilityDebugResolveStage(m_sceneResources);

		addRenderStage(m_cullEntriesStage);
		addRenderStage(m_cullingStage);
		addRenderStage(m_deferredMaterialsStage);
		addRenderStage(m_resolveStage);

		m_numberOfCommandBuffers = 1;
	}

	void RealtimePipeline::connectStages()
	{
		m_cullingStage->setInputConnection(CullingStage::CULLING_STAGE_CONNECTION_ENTRIES, m_cullEntriesStage->getOutputConnection(InstanceCullEntriesStage::INSTANCECULLENTRIES_STAGE_CONNECTION_ENTRIES));
		m_resolveStage->setInputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_VISIBILITY, m_deferredMaterialsStage->getOutputConnection(DeferredMaterialsStage::DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY));
		setOutput(NamedRenderPipelineTexture::FinalColor, m_resolveStage->getOutputConnection(VisibilityDebugResolveStage::VISIBILITYRESOLVE_STAGE_CONNECTION_COLOR));
	}

	JobHandle RealtimePipeline::update(const UpdateContext& cntx)
	{
		m_sceneResources->update(uvec2((uint32_t)m_renderResolutionWidth, (uint32_t)m_renderResolutionHeight));

		const RenderView& view = m_renderer->getCurrentRenderView();
		m_cullEntriesStage->setInstanceCount(m_sceneResources->getInstanceCount());
		m_cullingStage->setEntryCount(m_sceneResources->getInstanceCount());
		m_cullingStage->setMainView(view.getViewProjectionEngine(), view.getViewProjectionPlatform(), CULL_MASK_VISIBLE);
		return RenderPipelineBase::update(cntx);
	}
}
