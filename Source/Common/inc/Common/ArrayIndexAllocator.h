#pragma once

#include <stdint.h>
#include <Common/Vector.h>
#include <Common/Atomic.h>

namespace YAPT
{
	class ArrayIndexAllocator
	{
	public:

		const static uint32_t INVALID_INDEX = uint32_t(-1);

		ArrayIndexAllocator(uint32_t numberOf32bitMasks);
		virtual ~ArrayIndexAllocator();

		uint32_t allocate();
		void free(uint32_t index);

	protected:
		Vector<Atomic<uint32_t>> m_bitMasks;
		Atomic<uint32_t> m_lastAllocatedBitmaskIndex;

	};
}