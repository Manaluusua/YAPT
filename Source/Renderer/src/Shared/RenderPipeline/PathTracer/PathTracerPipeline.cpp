#include <Renderer/Shared/RenderPipeline/PathTracer/PathTracerPipeline.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Renderer/Shared/RenderPipeline/PathTracer/PathTraceStage.h>
#include <Renderer/Shared/RenderPipeline/TonemapStage.h>

namespace YAPT
{

	PathTracerPipeline::PathTracerPipeline(PathTraceStage::PathIntegratorType type)
		:m_pathTraceType(type),
		m_pathTraceStage(nullptr),
		m_tonemapStage(nullptr)
	{

	}
	PathTracerPipeline::~PathTracerPipeline()
	{

	}

	void PathTracerPipeline::initialize(const InitializeContext& cntx)
	{
		RenderPipelineBase::initialize(cntx);
	}
	void PathTracerPipeline::shutdown()
	{
		RenderPipelineBase::shutdown();
	}


	void PathTracerPipeline::createStages()
	{
		m_pathTraceStage = new PathTraceStage(m_renderer->getSceneGpuData()->getMaterialManager(), m_renderer->getSceneGpuData()->getMeshManager(), m_pathTraceType);
		m_tonemapStage = createTonemapStage(false, ResourceFormat::RGBA8_SRGB);

		addRenderStage(m_pathTraceStage);
		addRenderStage(m_tonemapStage);

		m_numberOfCommandBuffers = 2;
	}

	void PathTracerPipeline::connectStages()
	{
		m_tonemapStage->setInputConnection(TonemapStage::TONEMAP_STAGE_CONNECTION_COLOR, m_pathTraceStage->getOutputConnection(PathTraceStage::RAYTRACE_STAGE_CONNECTION_COLOR));
	}

	void PathTracerPipeline::afterRenderGraphCompiled()
	{
		RenderStageConnection conn = m_tonemapStage->getOutputConnection(TonemapStage::TONEMAP_STAGE_CONNECTION_COLOR);
		RenderGraphResourceId resId = getRenderGraph()->getRenderGraphResourceIdUsedInSlot(conn.node->getSortedIndex(), conn.slot);
		//copy source for readback, sampled by the present pipeline
		getRenderGraph()->markExtraUsageFlagsForResource(resId, RESOURCE_USAGE_COPY_SOURCE | RESOURCE_USAGE_SAMPLED_TEXTURE);

		setNamedResourceMapping(NamedRenderPipelineTexture::FinalColor, conn.node->getSortedIndex(), conn.slot);
	}

	JobHandle PathTracerPipeline::update(const UpdateContext& cntx)
	{
		return RenderPipelineBase::update(cntx);
	}
}