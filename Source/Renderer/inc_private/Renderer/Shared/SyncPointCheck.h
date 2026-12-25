#pragma once

#include <stdint.h>
#include <Common/CommonUtilities.h>

#ifndef NDEBUG

namespace YAPT
{
	//asserts the threading rules described at Renderer::prepare
	class SyncPointScope
	{
	public:
		SyncPointScope();
		~SyncPointScope();
		YAPT_NOCOPY(SyncPointScope);
	};

	class RendererCallScope
	{
	public:
		explicit RendererCallScope(bool submittingThreadOnly);
		~RendererCallScope();
		YAPT_NOCOPY(RendererCallScope);

	private:
		bool m_counted;
	};

	class RendererInternalWorkScope
	{
	public:
		RendererInternalWorkScope();
		~RendererInternalWorkScope();
		YAPT_NOCOPY(RendererInternalWorkScope);
	};

	void setSyncPointSubmittingThread();
}

//in prepare and render
#define YAPT_SYNC_POINT() YAPT::SyncPointScope syncPointScope
//in every call that is not allowed while a sync point runs
#define YAPT_RENDERER_CALL() YAPT::RendererCallScope rendererCallScope(false)
//in calls that are also only allowed on the thread that calls render
#define YAPT_RENDERER_CALL_SUBMITTING_THREAD() YAPT::RendererCallScope rendererCallScope(true)
//in work the renderer does on its own threads, it may make these calls at any time
#define YAPT_RENDERER_INTERNAL_WORK() YAPT::RendererInternalWorkScope rendererInternalWorkScope
#define YAPT_SET_SUBMITTING_THREAD() YAPT::setSyncPointSubmittingThread()

#else

#define YAPT_SYNC_POINT()
#define YAPT_RENDERER_CALL()
#define YAPT_RENDERER_CALL_SUBMITTING_THREAD()
#define YAPT_RENDERER_INTERNAL_WORK()
#define YAPT_SET_SUBMITTING_THREAD()

#endif
