#include <Common/CoalescingRangeAllocator.h>

#include <algorithm>
#include <assert.h>

namespace YAPT
{
	CoalescingRangeAllocator::CoalescingRangeAllocator(size_t capacity)
		:m_capacity(0)
	{
		grow(capacity);
	}

	size_t CoalescingRangeAllocator::allocate(size_t count, size_t alignment)
	{
		assert(count > 0 && alignment > 0);
		for (size_t i = 0; i < m_freeRanges.size(); ++i)
		{
			Range& range = m_freeRanges[i];
			size_t offset = (range.offset + alignment - 1) / alignment * alignment;
			size_t padding = offset - range.offset;
			if (padding > range.count || range.count - padding < count) continue;

			Range behind = { offset + count, range.count - padding - count };
			if (padding > 0)
			{
				range.count = padding;
				if (behind.count > 0)
				{
					insertRange(i + 1, behind);
				}
			}
			else if (behind.count > 0)
			{
				range = behind;
			}
			else
			{
				removeRange(i);
			}
			return offset;
		}
		return INVALID_OFFSET;
	}

	void CoalescingRangeAllocator::free(size_t offset, size_t count)
	{
		assert(count > 0 && offset + count <= m_capacity);
		const Range* behind = std::lower_bound(m_freeRanges.begin(), m_freeRanges.end(), offset, [](const Range& range, size_t value) { return range.offset < value; });
		size_t next = behind - m_freeRanges.begin();

		//overlapping a free range means it was freed twice
		assert(next == 0 || m_freeRanges[next - 1].offset + m_freeRanges[next - 1].count <= offset);
		assert(next == m_freeRanges.size() || offset + count <= m_freeRanges[next].offset);

		bool touchesPrevious = next > 0 && m_freeRanges[next - 1].offset + m_freeRanges[next - 1].count == offset;
		bool touchesNext = next < m_freeRanges.size() && offset + count == m_freeRanges[next].offset;
		if (touchesPrevious)
		{
			m_freeRanges[next - 1].count += count;
			if (touchesNext)
			{
				m_freeRanges[next - 1].count += m_freeRanges[next].count;
				removeRange(next);
			}
		}
		else if (touchesNext)
		{
			m_freeRanges[next].offset = offset;
			m_freeRanges[next].count += count;
		}
		else
		{
			insertRange(next, { offset, count });
		}
	}

	void CoalescingRangeAllocator::grow(size_t newCapacity)
	{
		assert(newCapacity >= m_capacity);
		if (newCapacity <= m_capacity) return;

		size_t oldCapacity = m_capacity;
		m_capacity = newCapacity;
		free(oldCapacity, newCapacity - oldCapacity);
	}

	size_t CoalescingRangeAllocator::getFreeCount() const
	{
		size_t count = 0;
		for (const Range& range : m_freeRanges)
		{
			count += range.count;
		}
		return count;
	}

	void CoalescingRangeAllocator::insertRange(size_t index, const Range& range)
	{
		m_freeRanges.push_back(range);
		std::rotate(m_freeRanges.begin() + index, m_freeRanges.end() - 1, m_freeRanges.end());
	}

	void CoalescingRangeAllocator::removeRange(size_t index)
	{
		std::move(m_freeRanges.begin() + index + 1, m_freeRanges.end(), m_freeRanges.begin() + index);
		m_freeRanges.pop_back();
	}
}
