#pragma once

#include <assert.h>
#include <malloc.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <new>
#include <type_traits>
#include <utility>
#include <initializer_list>

namespace YAPT
{
	namespace VectorDetail
	{
		template<typename T, size_t N>
		struct InlineStorage
		{
			T* getInlineData() { return reinterpret_cast<T*>(m_inlineBytes); }
			const T* getInlineData() const { return reinterpret_cast<const T*>(m_inlineBytes); }

			alignas(T) unsigned char m_inlineBytes[N * sizeof(T)];
		};

		template<typename T>
		struct InlineStorage<T, 0>
		{
			T* getInlineData() { return nullptr; }
			const T* getInlineData() const { return nullptr; }
		};
	}

	//layout is fixed by this header, so it can be a member of classes shared across modules
	//up to InlineCapacity elements are stored inside the object, growing past that moves them to the heap
	//heap memory comes from malloc/free, all modules share the same UCRT heap
	template<typename T, size_t InlineCapacity = 0>
	class Vector : private VectorDetail::InlineStorage<T, InlineCapacity>
	{
	public:
		typedef T value_type;
		typedef T* iterator;
		typedef const T* const_iterator;

		Vector()
			:m_data(this->getInlineData()),
			m_size(0),
			m_capacity(InlineCapacity)
		{
		}

		explicit Vector(size_t count)
			:Vector()
		{
			resize(count);
		}

		Vector(size_t count, const T& value)
			:Vector()
		{
			resize(count, value);
		}

		Vector(std::initializer_list<T> values)
			:Vector()
		{
			assign(values.begin(), values.end());
		}

		Vector(const Vector& other)
			:Vector()
		{
			assign(other.begin(), other.end());
		}

		Vector(Vector&& other) noexcept
			:Vector()
		{
			takeFrom(other);
		}

		~Vector()
		{
			destroyRange(m_data, m_data + m_size);
			releaseHeapStorage();
		}

		Vector& operator=(const Vector& other)
		{
			if (this != &other)
			{
				assign(other.begin(), other.end());
			}
			return *this;
		}

		Vector& operator=(Vector&& other) noexcept
		{
			if (this != &other)
			{
				clear();
				releaseHeapStorage();
				m_data = this->getInlineData();
				m_capacity = InlineCapacity;
				takeFrom(other);
			}
			return *this;
		}

		size_t size() const { return m_size; }
		size_t capacity() const { return m_capacity; }
		bool empty() const { return m_size == 0; }

		T* data() { return m_data; }
		const T* data() const { return m_data; }

		T* begin() { return m_data; }
		T* end() { return m_data + m_size; }
		const T* begin() const { return m_data; }
		const T* end() const { return m_data + m_size; }

		T& operator[](size_t index)
		{
			assert(index < m_size);
			return m_data[index];
		}
		const T& operator[](size_t index) const
		{
			assert(index < m_size);
			return m_data[index];
		}

		T& front()
		{
			assert(m_size > 0);
			return m_data[0];
		}
		const T& front() const
		{
			assert(m_size > 0);
			return m_data[0];
		}
		T& back()
		{
			assert(m_size > 0);
			return m_data[m_size - 1];
		}
		const T& back() const
		{
			assert(m_size > 0);
			return m_data[m_size - 1];
		}

		void reserve(size_t newCapacity)
		{
			if (newCapacity > m_capacity)
			{
				reallocate(newCapacity);
			}
		}

		void resize(size_t newSize)
		{
			if (newSize > m_size)
			{
				growForResize(newSize);
				constructDefault(m_data + m_size, newSize - m_size);
			}
			else
			{
				destroyRange(m_data + newSize, m_data + m_size);
			}
			m_size = newSize;
		}

		void resize(size_t newSize, const T& value)
		{
			if (newSize > m_size)
			{
				//value may live in this vector
				T copy(value);
				growForResize(newSize);
				for (size_t i = m_size; i < newSize; ++i)
				{
					new (m_data + i) T(copy);
				}
			}
			else
			{
				destroyRange(m_data + newSize, m_data + m_size);
			}
			m_size = newSize;
		}

		void clear()
		{
			destroyRange(m_data, m_data + m_size);
			m_size = 0;
		}

		template<typename InputIt, std::enable_if_t<!std::is_integral_v<InputIt>, int> = 0>
		void assign(InputIt first, InputIt last)
		{
			size_t count = (size_t)(last - first);
			clear();
			reserve(count);
			constructFrom(m_data, first, count);
			m_size = count;
		}

		void assign(size_t count, const T& value)
		{
			T copy(value);
			clear();
			resize(count, copy);
		}

		template<typename InputIt>
		void append(InputIt first, InputIt last)
		{
			size_t count = (size_t)(last - first);
			growForResize(m_size + count);
			constructFrom(m_data + m_size, first, count);
			m_size += count;
		}

		void push_back(const T& value)
		{
			emplace_back(value);
		}

		void push_back(T&& value)
		{
			emplace_back(std::move(value));
		}

		template<typename... Args>
		T& emplace_back(Args&&... args)
		{
			if (m_size == m_capacity)
			{
				//construct into the new storage before moving the old elements, args may point into this vector
				size_t newCapacity = grownCapacity(m_size + 1);
				T* newData = allocate(newCapacity);
				new (newData + m_size) T(std::forward<Args>(args)...);
				relocate(m_data, m_size, newData);
				releaseHeapStorage();
				m_data = newData;
				m_capacity = newCapacity;
			}
			else
			{
				new (m_data + m_size) T(std::forward<Args>(args)...);
			}
			++m_size;
			return m_data[m_size - 1];
		}

		void pop_back()
		{
			assert(m_size > 0);
			--m_size;
			m_data[m_size].~T();
		}

		bool isUsingInlineStorage() const
		{
			return InlineCapacity > 0 && m_data == this->getInlineData();
		}

	private:
		static T* allocate(size_t count)
		{
			if constexpr (alignof(T) > alignof(max_align_t))
			{
				return static_cast<T*>(_aligned_malloc(count * sizeof(T), alignof(T)));
			}
			else
			{
				return static_cast<T*>(malloc(count * sizeof(T)));
			}
		}

		static void deallocate(T* ptr)
		{
			if constexpr (alignof(T) > alignof(max_align_t))
			{
				_aligned_free(ptr);
			}
			else
			{
				free(ptr);
			}
		}

		static void destroyRange(T* first, T* last)
		{
			if constexpr (!std::is_trivially_destructible_v<T>)
			{
				for (; first != last; ++first)
				{
					first->~T();
				}
			}
		}

		static void constructDefault(T* dst, size_t count)
		{
			if constexpr (std::is_scalar_v<T> && !std::is_member_pointer_v<T>)
			{
				if (count > 0)
				{
					memset(dst, 0, count * sizeof(T));
				}
			}
			else
			{
				for (size_t i = 0; i < count; ++i)
				{
					new (dst + i) T();
				}
			}
		}

		template<typename InputIt>
		static void constructFrom(T* dst, InputIt src, size_t count)
		{
			if constexpr (std::is_trivially_copyable_v<T> && (std::is_same_v<InputIt, T*> || std::is_same_v<InputIt, const T*>))
			{
				if (count > 0)
				{
					memcpy(dst, src, count * sizeof(T));
				}
			}
			else
			{
				for (size_t i = 0; i < count; ++i, ++src)
				{
					new (dst + i) T(*src);
				}
			}
		}

		static void relocate(T* src, size_t count, T* dst)
		{
			if constexpr (std::is_trivially_copyable_v<T>)
			{
				if (count > 0)
				{
					memcpy(dst, src, count * sizeof(T));
				}
			}
			else
			{
				for (size_t i = 0; i < count; ++i)
				{
					new (dst + i) T(std::move(src[i]));
					src[i].~T();
				}
			}
		}

		size_t grownCapacity(size_t required) const
		{
			size_t doubled = m_capacity * 2;
			size_t newCapacity = doubled > required ? doubled : required;
			return newCapacity < 4 ? 4 : newCapacity;
		}

		//resize grows geometrically like std::vector, so growing with resize(size() + n) stays amortized O(1). reserve() stays exact
		void growForResize(size_t newSize)
		{
			if (newSize > m_capacity)
			{
				reallocate(grownCapacity(newSize));
			}
		}

		void reallocate(size_t newCapacity)
		{
			T* newData = allocate(newCapacity);
			relocate(m_data, m_size, newData);
			releaseHeapStorage();
			m_data = newData;
			m_capacity = newCapacity;
		}

		void releaseHeapStorage()
		{
			if (m_data != nullptr && !isUsingInlineStorage())
			{
				deallocate(m_data);
			}
		}

		//expects this to be empty and on inline storage
		void takeFrom(Vector& other)
		{
			if (other.isUsingInlineStorage())
			{
				relocate(other.m_data, other.m_size, m_data);
				m_size = other.m_size;
			}
			else
			{
				m_data = other.m_data;
				m_size = other.m_size;
				m_capacity = other.m_capacity;
				other.m_data = other.getInlineData();
				other.m_capacity = InlineCapacity;
			}
			other.m_size = 0;
		}

		T* m_data;
		size_t m_size;
		size_t m_capacity;
	};
}
