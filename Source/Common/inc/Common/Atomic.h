#pragma once

#include <stdint.h>
#include <intrin.h>
#include <type_traits>

namespace YAPT
{
	//32 or 64 bit integer whose layout is the plain integer, so it can be a member of classes shared across modules
	//all read-modify-write operations are sequentially consistent
	template<typename T>
	class Atomic
	{
		static_assert(std::is_integral_v<T> && (sizeof(T) == 4 || sizeof(T) == 8), "Atomic supports 32 and 64 bit integers");
		typedef std::conditional_t<sizeof(T) == 4, long, long long> Native;

	public:
		Atomic()
			:m_value(0)
		{
		}
		Atomic(T value)
			:m_value((Native)value)
		{
		}
		//not atomic, only for relocating storage that no other thread is using (e.g. Vector growth)
		Atomic(Atomic&& other) noexcept
			:m_value(other.m_value)
		{
		}
		Atomic(const Atomic&) = delete;
		Atomic& operator=(const Atomic&) = delete;

		T load() const
		{
			return (T)m_value;
		}

		void store(T value)
		{
			exchange(value);
		}

		T exchange(T value)
		{
			if constexpr (sizeof(T) == 4)
			{
				return (T)_InterlockedExchange(&m_value, (Native)value);
			}
			else
			{
				return (T)_InterlockedExchange64(&m_value, (Native)value);
			}
		}

		//returns the previous value
		T fetchAdd(T value)
		{
			if constexpr (sizeof(T) == 4)
			{
				return (T)_InterlockedExchangeAdd(&m_value, (Native)value);
			}
			else
			{
				return (T)_InterlockedExchangeAdd64(&m_value, (Native)value);
			}
		}

		T fetchOr(T value)
		{
			if constexpr (sizeof(T) == 4)
			{
				return (T)_InterlockedOr(&m_value, (Native)value);
			}
			else
			{
				return (T)_InterlockedOr64(&m_value, (Native)value);
			}
		}

		T fetchSub(T value)
		{
			return fetchAdd((T)(0 - value));
		}

		//returns true and stores desired when the current value equals expected, otherwise writes the current value to expected
		bool compareExchange(T& expected, T desired)
		{
			Native previous;
			if constexpr (sizeof(T) == 4)
			{
				previous = _InterlockedCompareExchange(&m_value, (Native)desired, (Native)expected);
			}
			else
			{
				previous = _InterlockedCompareExchange64(&m_value, (Native)desired, (Native)expected);
			}
			bool swapped = previous == (Native)expected;
			expected = (T)previous;
			return swapped;
		}

		operator T() const
		{
			return load();
		}

		Atomic& operator=(T value)
		{
			store(value);
			return *this;
		}

	private:
		volatile Native m_value;
	};
}
