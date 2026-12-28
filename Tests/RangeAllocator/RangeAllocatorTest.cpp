//Runs random allocations, frees and grows on CoalescingRangeAllocator and compares every result with a reference
//that keeps one flag per element. Then does the same with AccelerationStructureMemory over many frames, whose ranges
//must not be handed out again while a frame may still use them. Prints the number of operations and errors and exits
//with 0 when there were none.

#include <Common/CoalescingRangeAllocator.h>
#include <Common/Vector.h>
#include <Gfx/Common/AccelerationStructureMemory.h>

#include <algorithm>
#include <random>
#include <stdio.h>

using namespace YAPT;

namespace
{
	constexpr size_t OPERATIONS_PER_SEED = 20000;
	constexpr uint32_t SEED_COUNT = 10;
	constexpr size_t MAX_CAPACITY = 4096;
	constexpr size_t MAX_ERRORS_PRINTED = 20;
	constexpr size_t FRAMES_PER_SEED = 3000;
	constexpr size_t PIPELINE_LENGTH = 3;

	struct Allocation
	{
		size_t offset;
		size_t count;
	};

	class Reference
	{
	public:
		void grow(size_t capacity) { m_used.resize(capacity, 0); }
		size_t getCapacity() const { return m_used.size(); }

		size_t findFirstFit(size_t count, size_t alignment) const
		{
			size_t freeElements = 0;
			size_t start = 0;
			for (size_t i = 0; i < m_used.size(); ++i)
			{
				if (m_used[i])
				{
					freeElements = 0;
					continue;
				}
				if (freeElements == 0)
				{
					if (i % alignment != 0) continue;
					start = i;
				}
				if (++freeElements == count) return start;
			}
			return CoalescingRangeAllocator::INVALID_OFFSET;
		}

		bool isAll(const Allocation& range, char used) const
		{
			if (range.offset > m_used.size() || range.count > m_used.size() - range.offset) return false;
			return std::all_of(m_used.begin() + range.offset, m_used.begin() + range.offset + range.count, [used](char u) { return u == used; });
		}

		void set(const Allocation& range, char used)
		{
			std::fill_n(m_used.begin() + range.offset, range.count, used);
		}

		void countFree(size_t& elements, size_t& ranges) const
		{
			elements = 0;
			ranges = 0;
			for (size_t i = 0; i < m_used.size(); ++i)
			{
				if (m_used[i]) continue;
				++elements;
				if (i == 0 || m_used[i - 1]) ++ranges;
			}
		}

	private:
		Vector<char> m_used;
	};

	class Test
	{
	public:
		void run(uint32_t seed)
		{
			m_seed = seed;
			std::mt19937 random(seed);
			auto randomInRange = [&random](size_t first, size_t last) { return std::uniform_int_distribution<size_t>(first, last)(random); };

			CoalescingRangeAllocator allocator;
			Reference reference;
			Vector<Allocation> allocations;

			check(allocator.allocate(1) == CoalescingRangeAllocator::INVALID_OFFSET, "an empty allocator handed out a range");

			for (size_t operation = 0; operation < OPERATIONS_PER_SEED; ++operation)
			{
				++m_operations;
				//swings between filling up and emptying
				size_t allocatePercent = (operation / 1000) % 2 == 0 ? 65 : 35;
				if (allocations.empty() || randomInRange(0, 99) < allocatePercent)
				{
					size_t count = randomInRange(0, 9) == 0 ? randomInRange(1, 200) : randomInRange(1, 12);
					size_t alignment = randomInRange(0, 1) == 0 ? 1 : randomInRange(1, 16);
					size_t offset = allocator.allocate(count, alignment);
					size_t expected = reference.findFirstFit(count, alignment);
					if (!check(offset == expected, "the range is not the first one that fits")) return;

					if (offset == CoalescingRangeAllocator::INVALID_OFFSET)
					{
						size_t capacity = reference.getCapacity() + randomInRange(1, 256);
						if (capacity <= MAX_CAPACITY)
						{
							allocator.grow(capacity);
							reference.grow(capacity);
							check(allocator.getCapacity() == capacity, "wrong capacity after growing");
						}
						continue;
					}

					Allocation allocation = { offset, count };
					if (!check(offset % alignment == 0, "the range is not aligned")) return;
					if (!check(reference.isAll(allocation, 0), "the range overlaps another one or the end")) return;
					reference.set(allocation, 1);
					allocations.push_back(allocation);
				}
				else
				{
					freeOne(allocator, reference, allocations, randomInRange(0, allocations.size() - 1));
				}
				compareFreeRanges(allocator, reference);
			}

			while (!allocations.empty())
			{
				++m_operations;
				freeOne(allocator, reference, allocations, randomInRange(0, allocations.size() - 1));
			}
			compareFreeRanges(allocator, reference);
			check(allocator.getFreeRangeCount() == 1, "freeing everything did not leave one free range");
			check(allocator.getFreeCount() == allocator.getCapacity(), "freeing everything did not free every element");
			check(allocator.allocate(allocator.getCapacity()) == 0, "the empty allocator can't hand out its whole capacity");
			check(allocator.getFreeRangeCount() == 0, "a full allocator still has a free range");
		}

		void runAccelerationStructureMemory(uint32_t seed)
		{
			struct Range
			{
				AccelerationStructureRange memory;
				size_t block;
				size_t lastFrame; //that may use it, only of freed ranges
			};
			typedef AccelerationStructureMemory<size_t> Memory;

			m_seed = seed;
			std::mt19937 random(seed);
			auto randomInRange = [&random](size_t first, size_t last) { return std::uniform_int_distribution<size_t>(first, last)(random); };

			Memory memory(PIPELINE_LENGTH);
			Vector<size_t> blockSizes; //0 once a block was destroyed
			Vector<Range> used;
			Vector<Range> freed;

			auto createBlock = [&](size_t sizeInBytes)
			{
				blockSizes.push_back(sizeInBytes);
				return blockSizes.size() - 1;
			};
			auto destroyBlock = [&](size_t block)
			{
				check(blockSizes[block] > 0, "a block was destroyed twice");
				check(std::none_of(used.begin(), used.end(), [block](const Range& range) { return range.block == block; }), "a block in use was destroyed");
				blockSizes[block] = 0;
			};
			auto overlaps = [](const Range& a, const Range& b)
			{
				return a.block == b.block && a.memory.offsetInBytes < b.memory.offsetInBytes + b.memory.sizeInBytes && b.memory.offsetInBytes < a.memory.offsetInBytes + a.memory.sizeInBytes;
			};

			for (size_t frame = 0; frame < FRAMES_PER_SEED; ++frame)
			{
				bool isFilling = (frame / 500) % 2 == 0;
				for (size_t i = randomInRange(0, isFilling ? 4 : 1); i > 0; --i)
				{
					++m_operations;
					size_t size = randomInRange(1, 100) == 1 ? randomInRange(1, 48) * 1024 * 1024 : randomInRange(1, 1024 * 1024);
					Range range = { memory.allocate(size, createBlock), 0, 0 };
					range.block = memory.getBlockMemory(range.memory);
					if (!check(range.memory.sizeInBytes >= size && range.memory.offsetInBytes % Memory::ALIGNMENT_IN_BYTES == 0, "the memory is too small or not aligned")) return;
					if (!check(range.memory.offsetInBytes + range.memory.sizeInBytes <= blockSizes[range.block], "the memory is not inside of a block")) return;
					auto overlapsRange = [&](const Range& other) { return overlaps(range, other); };
					if (!check(std::none_of(used.begin(), used.end(), overlapsRange), "the memory is in use")) return;
					if (!check(std::none_of(freed.begin(), freed.end(), overlapsRange), "a frame in flight may still use the memory")) return;
					used.push_back(range);
				}
				for (size_t i = randomInRange(0, isFilling ? 1 : 4); i > 0 && !used.empty(); --i)
				{
					++m_operations;
					std::swap(used[randomInRange(0, used.size() - 1)], used.back());
					memory.free(used.back().memory);
					freed.push_back(used.back());
					freed.back().lastFrame = frame;
					used.pop_back();
				}

				//the start of the next frame, which waits for the one PIPELINE_LENGTH before it
				for (size_t i = 0; i < freed.size();)
				{
					if (freed[i].lastFrame + PIPELINE_LENGTH <= frame + 1)
					{
						std::swap(freed[i], freed.back());
						freed.pop_back();
					}
					else
					{
						++i;
					}
				}
				memory.startFrame(destroyBlock);
			}

			for (const Range& range : used)
			{
				memory.free(range.memory);
			}
			used.clear();
			for (size_t i = 0; i <= PIPELINE_LENGTH; ++i)
			{
				memory.startFrame(destroyBlock);
			}
			check(std::all_of(blockSizes.begin(), blockSizes.end(), [](size_t size) { return size == 0; }), "freeing everything did not destroy every block");
		}

		size_t getOperationCount() const { return m_operations; }
		size_t getErrorCount() const { return m_errors; }

	private:
		static void freeOne(CoalescingRangeAllocator& allocator, Reference& reference, Vector<Allocation>& allocations, size_t index)
		{
			Allocation allocation = allocations[index];
			allocations[index] = allocations.back();
			allocations.pop_back();
			allocator.free(allocation.offset, allocation.count);
			reference.set(allocation, 0);
		}

		void compareFreeRanges(const CoalescingRangeAllocator& allocator, const Reference& reference)
		{
			size_t elements;
			size_t ranges;
			reference.countFree(elements, ranges);
			check(allocator.getFreeCount() == elements, "wrong number of free elements");
			check(allocator.getFreeRangeCount() == ranges, "wrong number of free ranges, neighbours were not merged");
		}

		bool check(bool condition, const char* error)
		{
			if (!condition && ++m_errors <= MAX_ERRORS_PRINTED)
			{
				printf("  seed %u, operation %zu: %s\n", m_seed, m_operations, error);
			}
			return condition;
		}

		uint32_t m_seed = 0;
		size_t m_operations = 0;
		size_t m_errors = 0;
	};
}

int main()
{
	Test test;
	for (uint32_t seed = 0; seed < SEED_COUNT; ++seed)
	{
		test.run(seed);
		test.runAccelerationStructureMemory(seed);
	}
	printf("%zu operations, %zu errors\n%s\n", test.getOperationCount(), test.getErrorCount(), test.getErrorCount() == 0 ? "PASSED" : "FAILED");
	return test.getErrorCount() == 0 ? 0 : 1;
}
