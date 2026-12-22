#include <Gfx/Common/GpuTimerFrameStore.h>
#include <algorithm>
#include <assert.h>
#include <string.h>

namespace YAPT
{
	void GpuTimerFrameStore::initialize(uint32_t frameSlotCount)
	{
		assert(!isInitialized());
		m_slots.reset(new Slot[frameSlotCount]);
		for (uint32_t i = 0; i < frameSlotCount; ++i)
		{
			m_slots[i].timers.reset(new TimerRecord[TIMERS_PER_FRAME]);
			m_slots[i].names.reset(new char[NAME_BYTES_PER_FRAME]);
		}
		m_slotCount = frameSlotCount;
		m_currentSlot = NO_SLOT;
	}

	void GpuTimerFrameStore::beginFrame(uint32_t slot, uint64_t frameNumber)
	{
		Slot& s = m_slots[slot];
		s.timerCount.store(0);
		s.nameBytes.store(0);
		s.frameNumber = frameNumber;
		s.used = true;
		m_currentSlot = slot;
	}

	GpuTimerId GpuTimerFrameStore::beginTimer(const char* name, uint32_t& beginQueryOut)
	{
		if (!m_enabled.load() || m_currentSlot == NO_SLOT)
		{
			return INVALID_GPU_TIMER;
		}

		Slot& s = m_slots[m_currentSlot];
		uint32_t index = s.timerCount.fetch_add(1);
		if (index >= TIMERS_PER_FRAME)
		{
			return INVALID_GPU_TIMER;
		}

		TimerRecord& record = s.timers[index];
		record.ended = false;
		record.nameOffset = INVALID_NAME_OFFSET;
		if (name != nullptr)
		{
			uint32_t length = (uint32_t)strlen(name) + 1;
			uint32_t offset = s.nameBytes.fetch_add(length);
			if (offset + length <= NAME_BYTES_PER_FRAME)
			{
				memcpy(s.names.get() + offset, name, length);
				record.nameOffset = offset;
			}
		}

		beginQueryOut = getFirstQuery(m_currentSlot) + index * 2;
		return m_currentSlot * TIMERS_PER_FRAME + index;
	}

	bool GpuTimerFrameStore::endTimer(GpuTimerId timer, uint32_t& endQueryOut)
	{
		if (timer == INVALID_GPU_TIMER)
		{
			return false;
		}
		uint32_t slot = timer / TIMERS_PER_FRAME;
		uint32_t index = timer % TIMERS_PER_FRAME;
		assert(slot == m_currentSlot && "a GPU timer has to end in the frame it began");

		m_slots[slot].timers[index].ended = true;
		endQueryOut = getFirstQuery(slot) + index * 2 + 1;
		return true;
	}

	uint32_t GpuTimerFrameStore::getTimerCount(uint32_t slot) const
	{
		return std::min(m_slots[slot].timerCount.load(), TIMERS_PER_FRAME);
	}

	void GpuTimerFrameStore::collect(uint32_t slot, const uint64_t* timestamps, const uint8_t* available, double nanosecondsPerTick)
	{
		m_results.clear();
		m_resultNames.clear();

		const Slot& s = m_slots[slot];
		uint32_t timerCount = getTimerCount(slot);
		if (!s.used || timerCount == 0 || timestamps == nullptr)
		{
			return;
		}

		size_t nameBytes = 0;
		for (uint32_t i = 0; i < timerCount; ++i)
		{
			const TimerRecord& record = s.timers[i];
			if (record.nameOffset != INVALID_NAME_OFFSET)
			{
				nameBytes += strlen(s.names.get() + record.nameOffset) + 1;
			}
		}
		m_resultNames.resize(nameBytes + 1);
		m_resultNames[0] = '\0';

		size_t nameOffset = 1;
		for (uint32_t i = 0; i < timerCount; ++i)
		{
			const TimerRecord& record = s.timers[i];
			uint32_t beginQuery = i * 2;
			uint32_t endQuery = beginQuery + 1;
			if (!record.ended || (available && (!available[beginQuery] || !available[endQuery])) || timestamps[endQuery] < timestamps[beginQuery])
			{
				continue;
			}

			//sized above, so the pointers stay valid
			GpuTimerResult result;
			result.name = m_resultNames.data();
			if (record.nameOffset != INVALID_NAME_OFFSET)
			{
				const char* name = s.names.get() + record.nameOffset;
				size_t length = strlen(name) + 1;
				memcpy(m_resultNames.data() + nameOffset, name, length);
				result.name = m_resultNames.data() + nameOffset;
				nameOffset += length;
			}
			result.beginTicks = timestamps[beginQuery];
			result.endTicks = timestamps[endQuery];
			m_results.push_back(result);
		}

		m_resultFrameNumber = s.frameNumber;
		m_resultNanosecondsPerTick = nanosecondsPerTick;
	}

	bool GpuTimerFrameStore::getResults(GpuTimerFrameResults& results) const
	{
		if (m_results.empty())
		{
			return false;
		}
		results.frameNumber = m_resultFrameNumber;
		results.timers = m_results.data();
		results.timerCount = m_results.size();
		results.nanosecondsPerTick = m_resultNanosecondsPerTick;
		return true;
	}
}
