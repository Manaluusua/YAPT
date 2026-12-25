#include <Renderer/Shared/SyncPointCheck.h>

#ifndef NDEBUG

#include <assert.h>
#include <atomic>
#include <thread>

namespace YAPT
{
	namespace
	{
		constexpr uint32_t SYNC_POINT_ACTIVE = 0x80000000;

		//the active bit and the number of calls in progress
		std::atomic<uint32_t> s_state{ 0 };
		std::thread::id s_submittingThread;
		thread_local uint32_t t_internalWorkDepth = 0;
	}

	void setSyncPointSubmittingThread()
	{
		s_submittingThread = std::this_thread::get_id();
	}

	SyncPointScope::SyncPointScope()
	{
		uint32_t previous = s_state.fetch_or(SYNC_POINT_ACTIVE);
		assert((previous & SYNC_POINT_ACTIVE) == 0 && "prepare or render called while another one runs");
		assert(previous == 0 && "prepare or render called while another thread is in a renderer call");
		++t_internalWorkDepth;
	}
	SyncPointScope::~SyncPointScope()
	{
		--t_internalWorkDepth;
		s_state.fetch_and(~SYNC_POINT_ACTIVE);
	}

	RendererCallScope::RendererCallScope(bool submittingThreadOnly)
		:m_counted(t_internalWorkDepth == 0)
	{
		if (m_counted)
		{
			assert((!submittingThreadOnly || s_submittingThread == std::this_thread::get_id()) && "only allowed on the thread that calls render");
			uint32_t previous = s_state.fetch_add(1);
			assert((previous & SYNC_POINT_ACTIVE) == 0 && "renderer call from another thread while prepare or render runs");
		}
	}
	RendererCallScope::~RendererCallScope()
	{
		if (m_counted)
		{
			s_state.fetch_sub(1);
		}
	}

	RendererInternalWorkScope::RendererInternalWorkScope()
	{
		++t_internalWorkDepth;
	}
	RendererInternalWorkScope::~RendererInternalWorkScope()
	{
		--t_internalWorkDepth;
	}
}

#endif
