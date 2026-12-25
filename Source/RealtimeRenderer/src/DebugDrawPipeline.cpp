#include <RealtimeRenderer/DebugDrawPipeline.h>
#include <RealtimeRenderer/MeshDebugStage.h>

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
		setOutput(NamedRenderPipelineTexture::FinalColor, m_meshDebugStage->getOutputConnection(MeshDebugStage::MESHDEBUG_STAGE_CONNECTION_COLOR));
	}
}