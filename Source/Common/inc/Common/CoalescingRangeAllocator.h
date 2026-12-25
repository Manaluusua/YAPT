#pragma once

#include <Common/Vector.h>

namespace YAPT
{
	//hands out ranges of [0, capacity), first fit. Freed ranges merge with their free neighbours. Not thread safe
	class CoalescingRangeAllocator
	{
	public:
		static constexpr size_t INVALID_OFFSET = size_t(-1);

		CoalescingRangeAllocator(size_t capacity = 0);

		//INVALID_OFFSET when no free range is large enough
		size_t allocate(size_t count, size_t alignment = 1);
		void free(size_t offset, size_t count);
		//allocated ranges stay where they are
		void grow(size_t newCapacity);

		size_t getCapacity() const { return m_capacity; }
		size_t getFreeCount() const;
		size_t getFreeRangeCount() const { return m_freeRanges.size(); }

	private:
		struct Range
		{
			size_t offset;
			size_t count;
		};

		void insertRange(size_t index, const Range& range);
		void removeRange(size_t index);

		//sorted by offset, never touching each other
		Vector<Range> m_freeRanges;
		size_t m_capacity;
	};
}
