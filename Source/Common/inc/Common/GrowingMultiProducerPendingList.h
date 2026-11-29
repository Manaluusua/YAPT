#pragma once

#include <atomic>
#include <mutex>
#include <algorithm>
#include <cstddef>

namespace YAPT
{
	//Multiple producers can add concurrently, pointers returned by add stay valid until clear.
	//Storage grows in blocks that never move. getAll/count/clear are for a single consumer with no concurrent producers.
	template<typename T>
	class GrowingMultiProducerPendingList
	{
		struct Block
		{
			T* entries;
			size_t capacity;
			std::atomic<size_t> used;
			Block* next;
		};

	public:

		class Iterator
		{
		public:
			Iterator(Block* block, size_t index) : m_block(block), m_index(index) { skipEmpty(); }

			T& operator*() const { return m_block->entries[m_index]; }
			T* operator->() const { return &m_block->entries[m_index]; }
			Iterator& operator++() { ++m_index; skipEmpty(); return *this; }
			bool operator==(const Iterator& o) const { return m_block == o.m_block && m_index == o.m_index; }
			bool operator!=(const Iterator& o) const { return !(*this == o); }

		private:
			void skipEmpty()
			{
				while (m_block != nullptr && m_index >= m_block->used.load(std::memory_order_acquire))
				{
					m_block = m_block->next;
					m_index = 0;
				}
			}

			Block* m_block;
			size_t m_index;
		};

		class Range
		{
		public:
			explicit Range(Block* first) : m_first(first) {}
			Iterator begin() const { return Iterator(m_first, 0); }
			Iterator end() const { return Iterator(nullptr, 0); }

		private:
			Block* m_first;
		};

		GrowingMultiProducerPendingList(size_t initialSize);
		~GrowingMultiProducerPendingList();

		GrowingMultiProducerPendingList(const GrowingMultiProducerPendingList&) = delete;
		GrowingMultiProducerPendingList& operator=(const GrowingMultiProducerPendingList&) = delete;

		T* add(size_t count);
		Range getAll() const { return Range(m_first); }

		size_t count() const;
		void clear();

	private:

		static Block* createBlock(size_t capacity);
		static void destroyBlock(Block* block);

		void grow(Block* full, size_t count);

		std::mutex m_growMutex;
		std::atomic<Block*> m_current;
		Block* m_first;
	};

	template<typename T>
	GrowingMultiProducerPendingList<T>::GrowingMultiProducerPendingList(size_t initialSize)
	{
		m_first = createBlock(std::max<size_t>(initialSize, 1));
		m_current.store(m_first);
	}

	template<typename T>
	GrowingMultiProducerPendingList<T>::~GrowingMultiProducerPendingList()
	{
		Block* b = m_first;
		while (b != nullptr)
		{
			Block* next = b->next;
			destroyBlock(b);
			b = next;
		}
	}

	template<typename T>
	typename GrowingMultiProducerPendingList<T>::Block* GrowingMultiProducerPendingList<T>::createBlock(size_t capacity)
	{
		Block* b = new Block;
		b->entries = new T[capacity];
		b->capacity = capacity;
		b->used.store(0, std::memory_order_relaxed);
		b->next = nullptr;
		return b;
	}

	template<typename T>
	void GrowingMultiProducerPendingList<T>::destroyBlock(Block* block)
	{
		delete[] block->entries;
		delete block;
	}

	template<typename T>
	T* GrowingMultiProducerPendingList<T>::add(size_t count)
	{
		while (true)
		{
			Block* b = m_current.load(std::memory_order_acquire);
			size_t used = b->used.load(std::memory_order_relaxed);

			if (used + count <= b->capacity)
			{
				if (b->used.compare_exchange_weak(used, used + count, std::memory_order_acq_rel))
				{
					return b->entries + used;
				}
			}
			else
			{
				grow(b, count);
			}
		}
	}

	template<typename T>
	void GrowingMultiProducerPendingList<T>::grow(Block* full, size_t count)
	{
		std::lock_guard<std::mutex> lock(m_growMutex);
		if (m_current.load(std::memory_order_relaxed) != full)
		{
			return;
		}

		size_t totalCapacity = 0;
		for (Block* b = m_first; b != nullptr; b = b->next)
		{
			totalCapacity += b->capacity;
		}

		Block* newBlock = createBlock(std::max(count, std::max<size_t>(totalCapacity, 16)));
		full->next = newBlock;
		m_current.store(newBlock, std::memory_order_release);
	}

	template<typename T>
	size_t GrowingMultiProducerPendingList<T>::count() const
	{
		size_t c = 0;
		for (const Block* b = m_first; b != nullptr; b = b->next)
		{
			c += b->used.load(std::memory_order_acquire);
		}
		return c;
	}

	template<typename T>
	void GrowingMultiProducerPendingList<T>::clear()
	{
		if (m_first->next == nullptr)
		{
			m_first->used.store(0, std::memory_order_relaxed);
			return;
		}

		//the list grew, replace the chain with one block big enough for all of it so later frames stay in a single block
		size_t totalCapacity = 0;
		Block* b = m_first;
		while (b != nullptr)
		{
			totalCapacity += b->capacity;
			Block* next = b->next;
			destroyBlock(b);
			b = next;
		}

		m_first = createBlock(totalCapacity);
		m_current.store(m_first, std::memory_order_release);
	}

}
