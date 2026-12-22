#pragma once

#include <Gfx/GfxTypes.h>
#include <atomic>
#include <memory>
#include <vector>

namespace YAPT
{
	//bookkeeping of the GPU timers: every frame slot owns a fixed range of timestamp queries (begin and end per timer), the backends write, resolve and read them
	class GpuTimerFrameStore
	{
	public:
		static constexpr uint32_t TIMERS_PER_FRAME = 2048;
		static constexpr uint32_t QUERIES_PER_FRAME = TIMERS_PER_FRAME * 2;
		static constexpr uint32_t NAME_BYTES_PER_FRAME = 64 * 1024;
		static constexpr uint32_t NO_SLOT = uint32_t(-1);

		void initialize(uint32_t frameSlotCount);
		bool isInitialized() const { return m_slotCount != 0; }
		uint32_t getQueryCount() const { return m_slotCount * QUERIES_PER_FRAME; }
		uint32_t getSlotCount() const { return m_slotCount; }

		void setEnabled(bool enabled) { m_enabled.store(enabled); }
		bool isEnabled() const { return m_enabled.load(); }

		//executeBegin, once the frame that used the slot before has completed and was collected
		void beginFrame(uint32_t slot, uint64_t frameNumber);

		//while recording, from any thread
		GpuTimerId beginTimer(const char* name, uint32_t& beginQueryOut);
		bool endTimer(GpuTimerId timer, uint32_t& endQueryOut);

		uint32_t getCurrentSlot() const { return m_currentSlot; }
		uint32_t getFirstQuery(uint32_t slot) const { return slot * QUERIES_PER_FRAME; }
		uint32_t getTimerCount(uint32_t slot) const;
		bool isTimerEnded(uint32_t slot, uint32_t timerIndex) const { return m_slots[slot].timers[timerIndex].ended; }

		//timestamps[i] belongs to query getFirstQuery(slot) + i, available nullptr when all of them are
		void collect(uint32_t slot, const uint64_t* timestamps, const uint8_t* available, double nanosecondsPerTick);
		bool getResults(GpuTimerFrameResults& results) const;

	private:
		static constexpr uint32_t INVALID_NAME_OFFSET = uint32_t(-1);

		struct TimerRecord
		{
			uint32_t nameOffset;
			bool ended;
		};

		struct Slot
		{
			std::atomic<uint32_t> timerCount = 0;
			std::atomic<uint32_t> nameBytes = 0;
			uint64_t frameNumber = 0;
			bool used = false;
			std::unique_ptr<TimerRecord[]> timers;
			std::unique_ptr<char[]> names;
		};

		std::unique_ptr<Slot[]> m_slots;
		uint32_t m_slotCount = 0;
		uint32_t m_currentSlot = NO_SLOT;
		std::atomic<bool> m_enabled = false;

		std::vector<GpuTimerResult> m_results;
		std::vector<char> m_resultNames;
		uint64_t m_resultFrameNumber = 0;
		double m_resultNanosecondsPerTick = 0.0;
	};
}
