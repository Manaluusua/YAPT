#include <Renderer/Shared/RenderPipeline/DebugDrawPipeline.h>
#include <Renderer/Shared/RenderPipeline/MeshDebugStage.h>

namespace YAPT
{

	DebugDrawPipeline::DebugDrawPipeline()
		:m_meshDebugStage(nullptr)
	{

	}
	DebugDrawPipeline::~DebugDrawPipeline()
	{

	}


	void DebugDrawPipeline::createStages()
	{
		m_meshDebugStage = new MeshDebugStage(false);

		addRenderStage(m_meshDebugStage);

		m_numberOfCommandBuffers = 1;
	}

	void DebugDrawPipeline::connectStages()
	{
	}

	void DebugDrawPipeline::afterRenderGraphCompiled()
	{
		RenderStageConnection conn = m_meshDebugStage->getOutputConnection(MeshDebugStage::MESHDEBUG_STAGE_CONNECTION_COLOR);
		RenderGraphResourceId resId = getRenderGraph()->getRenderGraphResourceIdUsedInSlot(conn.node->getSortedIndex(), conn.slot);
		//copy source for readback, sampled by the present pipeline
		getRenderGraph()->markExtraUsageFlagsForResource(resId, RESOURCE_USAGE_COPY_SOURCE | RESOURCE_USAGE_SAMPLED_TEXTURE);

		setNamedResourceMapping(NamedRenderPipelineTexture::FinalColor, conn.node->getSortedIndex(), conn.slot);
	}
}