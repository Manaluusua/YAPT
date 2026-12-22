#pragma once

#include <Gfx/GfxApi.h>
#include <Renderer/Renderer.h>
#include <vector>

namespace YAPT
{
	//sends the GPU timers of completed frames to Tracy as zones of one calibrated GPU context, does nothing without YAPT_PROFILER_ENABLED
	class GpuProfiler
	{
	public:
		GpuProfiler(GfxApiHandle gfx, GraphicsBackend backend);

		//every frame on the render thread, after executeBegin
		void update();

	private:
#ifdef YAPT_PROFILER_ENABLED
		bool sampleClocks(int64_t& gpuTicksNow, int64_t& qpcNow);
		bool createContext(double nanosecondsPerTick);
		void calibrate(int64_t referenceQpc);
		void emitZones(const GpuTimerFrameResults& results);
		void beginZone(const char* name, uint64_t ticks);
		void endZone(uint64_t ticks);

		GfxApiHandle m_gfx;
		GraphicsBackend m_backend;
		int64_t m_qpcFrequency = 0;
		bool m_contextCreated = false;
		bool m_calibrationWarningLogged = false;
		bool m_wasConnected = false;
		uint8_t m_context = 0;
		uint16_t m_nextQueryId = 0;
		//the profiler's calibration reference: the context's creation after a (re)connect, the last calibration after that
		int64_t m_contextCreationQpc = 0;
		int64_t m_lastCalibrationQpc = 0;

		std::vector<GpuTimerResult> m_sortedTimers;
		std::vector<uint64_t> m_openZoneEnds;
#endif
	};
}
