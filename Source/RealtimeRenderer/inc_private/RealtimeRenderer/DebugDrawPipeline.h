#ifndef YAPT_SHARED_DEBUGDRAWPIPELINE_H
#define YAPT_SHARED_DEBUGDRAWPIPELINE_H

#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <RealtimeRenderer/MeshDebugStage.h>

namespace YAPT
{
	class DebugDrawPipeline : public RenderPipelineBase
	{
	public:
		DebugDrawPipeline();
		virtual ~DebugDrawPipeline();

	protected:
		virtual void createStages() override;
		virtual void connectStages() override;

		MeshDebugStage* m_meshDebugStage;


	};
}
#endif