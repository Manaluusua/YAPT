#include <Renderer/Shared/GpuProfiler.h>

#ifdef YAPT_PROFILER_ENABLED
#include <Common/Logger.h>
#include <tracy/Tracy.hpp>
#include <tracy/TracyC.h>
#include <windows.h>
#include <algorithm>
#include <string.h>
#endif

namespace YAPT
{
#ifdef YAPT_PROFILER_ENABLED
	namespace
	{
		const double CALIBRATION_INTERVAL_IN_SECONDS = 1.0;
		//closer calibrations would divide by a GPU delta of almost nothing
		const double MIN_CALIBRATION_INTERVAL_IN_SECONDS = 0.1;
		const char ZONE_SOURCE[] = "GPU";
	}

	GpuProfiler::GpuProfiler(GfxApiHandle gfx, GraphicsBackend backend)
		:m_gfx(gfx),
		m_backend(backend)
	{
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		m_qpcFrequency = frequency.QuadPart;
	}

	void GpuProfiler::update()
	{
		//checked once, the zones of a frame are emitted together so a connection can't split a begin from its end
		bool connected = ___tracy_connected() != 0;
		bool reconnected = connected && !m_wasConnected;
		m_wasConnected = connected;
		if (!connected)
		{
			return;
		}

		GpuTimerFrameResults results = {};
		if (!Gfx::getCompletedGpuTimers(m_gfx, results) || results.timerCount == 0)
		{
			return;
		}

		if (!m_contextCreated)
		{
			if (!createContext(results.nanosecondsPerTick))
			{
				return;
			}
		}
		else
		{
			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			if (reconnected)
			{
				//a new connection gets the context as it was created, not the later calibrations
				calibrate(m_contextCreationQpc);
			}
			else if ((double)(now.QuadPart - m_lastCalibrationQpc) >= CALIBRATION_INTERVAL_IN_SECONDS * (double)m_qpcFrequency)
			{
				calibrate(m_lastCalibrationQpc);
			}
		}

		emitZones(results);
	}

	//the calibration's GPU timestamp moved to now with the QPC time that passed since it was taken
	bool GpuProfiler::sampleClocks(int64_t& gpuTicksNow, int64_t& qpcNow)
	{
		GpuClockCalibration calibration = {};
		if (!Gfx::getGpuClockCalibration(m_gfx, calibration) || calibration.nanosecondsPerTick <= 0.0)
		{
			return false;
		}
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		double gpuTicksPerQpcTick = (1e9 / (double)m_qpcFrequency) / calibration.nanosecondsPerTick;
		gpuTicksNow = (int64_t)calibration.gpuTicks + (int64_t)((double)(now.QuadPart - (int64_t)calibration.cpuQpcTicks) * gpuTicksPerQpcTick);
		qpcNow = now.QuadPart;
		return true;
	}

	bool GpuProfiler::createContext(double nanosecondsPerTick)
	{
		int64_t gpuTicksNow;
		int64_t qpcNow;
		if (!sampleClocks(gpuTicksNow, qpcNow))
		{
			if (!m_calibrationWarningLogged)
			{
				YAPT_LOG_WARNING("The GPU clock can't be calibrated against the CPU clock, GPU timers are not sent to Tracy");
				m_calibrationWarningLogged = true;
			}
			return false;
		}

		m_context = (uint8_t)tracy::GetGpuCtxCounter().fetch_add(1, std::memory_order_relaxed);

		___tracy_gpu_new_context_data context = {};
		context.gpuTime = gpuTicksNow;
		context.period = (float)nanosecondsPerTick;
		context.context = m_context;
		context.flags = tracy::GpuContextCalibration;
		context.type = (uint8_t)(m_backend == GraphicsBackend::Vulkan ? tracy::GpuContextType::Vulkan : tracy::GpuContextType::Direct3D12);
		___tracy_emit_gpu_new_context_serial(context);

		const char* name = m_backend == GraphicsBackend::Vulkan ? "GPU Vulkan" : "GPU DirectX12";
		___tracy_gpu_context_name_data contextName = {};
		contextName.context = m_context;
		contextName.name = name;
		contextName.len = (uint16_t)strlen(name);
		___tracy_emit_gpu_context_name_serial(contextName);

		m_contextCreationQpc = qpcNow;
		m_lastCalibrationQpc = qpcNow;
		m_contextCreated = true;
		return true;
	}

	//the profiler corrects the GPU clock's drift with the CPU time since its reference against the GPU time since it
	void GpuProfiler::calibrate(int64_t referenceQpc)
	{
		int64_t gpuTicksNow;
		int64_t qpcNow;
		if (!sampleClocks(gpuTicksNow, qpcNow))
		{
			return;
		}
		double secondsSinceReference = (double)(qpcNow - referenceQpc) / (double)m_qpcFrequency;
		if (secondsSinceReference < MIN_CALIBRATION_INTERVAL_IN_SECONDS)
		{
			return;
		}

		___tracy_gpu_calibration_data calibration = {};
		calibration.gpuTime = gpuTicksNow;
		calibration.cpuDelta = (int64_t)(secondsSinceReference * 1e9);
		calibration.context = m_context;
		___tracy_emit_gpu_calibration_serial(calibration);
		m_lastCalibrationQpc = qpcNow;
	}

	//the profiler nests zones by the order they begin and end in, the timers come unordered and from command buffers that may overlap
	void GpuProfiler::emitZones(const GpuTimerFrameResults& results)
	{
		m_sortedTimers.assign(results.timers, results.timers + results.timerCount);
		std::sort(m_sortedTimers.begin(), m_sortedTimers.end(), [](const GpuTimerResult& a, const GpuTimerResult& b)
			{
				return a.beginTicks != b.beginTicks ? a.beginTicks < b.beginTicks : a.endTicks > b.endTicks;
			});

		m_openZoneEnds.clear();
		for (const GpuTimerResult& timer : m_sortedTimers)
		{
			uint64_t begin = timer.beginTicks;
			uint64_t end = timer.endTicks;
			//close the zones this one is not inside of, one that only overlaps it is cut short at its start
			while (!m_openZoneEnds.empty() && (m_openZoneEnds.back() <= begin || m_openZoneEnds.back() < end))
			{
				endZone(std::min(m_openZoneEnds.back(), begin));
				m_openZoneEnds.pop_back();
			}
			beginZone(timer.name, begin);
			m_openZoneEnds.push_back(std::max(begin, end));
		}
		while (!m_openZoneEnds.empty())
		{
			endZone(m_openZoneEnds.back());
			m_openZoneEnds.pop_back();
		}
	}

	void GpuProfiler::beginZone(const char* name, uint64_t ticks)
	{
		size_t nameLength = strlen(name);
		uint16_t queryId = m_nextQueryId++;

		___tracy_gpu_zone_begin_data zone = {};
		zone.srcloc = ___tracy_alloc_srcloc_name(0, ZONE_SOURCE, sizeof(ZONE_SOURCE) - 1, name, nameLength, name, nameLength, 0);
		zone.queryId = queryId;
		zone.context = m_context;
		___tracy_emit_gpu_zone_begin_alloc_serial(zone);

		___tracy_gpu_time_data time = {};
		time.gpuTime = (int64_t)ticks;
		time.queryId = queryId;
		time.context = m_context;
		___tracy_emit_gpu_time_serial(time);
	}

	void GpuProfiler::endZone(uint64_t ticks)
	{
		uint16_t queryId = m_nextQueryId++;

		___tracy_gpu_zone_end_data zone = {};
		zone.queryId = queryId;
		zone.context = m_context;
		___tracy_emit_gpu_zone_end_serial(zone);

		___tracy_gpu_time_data time = {};
		time.gpuTime = (int64_t)ticks;
		time.queryId = queryId;
		time.context = m_context;
		___tracy_emit_gpu_time_serial(time);
	}
#else
	GpuProfiler::GpuProfiler(GfxApiHandle gfx, GraphicsBackend backend)
	{

	}

	void GpuProfiler::update()
	{

	}
#endif
}
