#pragma once

#include <Common/CoalescingRangeAllocator.h>
#include <Common/CommonUtilities.h>
#include <Common/Vector.h>
#include <algorithm>
#include <stddef.h>
#include <utility>

namespace YAPT
{
	struct AccelerationStructureRange
	{
		size_t block = 0;
		size_t offsetInBytes = 0;
		size_t sizeInBytes = 0;
	};

	//places bottom level acceleration structures in shared blocks, whose memory the backend creates and destroys.
	//only from the thread that calls executeBegin, or while it is idle
	template<typename BlockMemory>
	class AccelerationStructureMemory
	{
	public:
		static constexpr size_t BLOCK_SIZE_IN_BYTES = 32 * 1024 * 1024;
		static constexpr size_t ALIGNMENT_IN_BYTES = 256; //required by both APIs

		explicit AccelerationStructureMemory(size_t pipelineLength)
			:m_pendingFree(pipelineLength + 1),
			m_frameSlot(0)
		{

		}

		YAPT_NOCOPY(AccelerationStructureMemory);

		//createBlock(sizeInBytes) returns the memory of a new block
		template<typename CreateBlock>
		AccelerationStructureRange allocate(size_t sizeInBytes, CreateBlock&& createBlock)
		{
			sizeInBytes = align(sizeInBytes, ALIGNMENT_IN_BYTES);
			size_t newBlock = m_blocks.size();
			for (size_t i = 0; i < m_blocks.size(); ++i)
			{
				if (!m_blocks[i].isUsed())
				{
					newBlock = std::min(newBlock, i);
					continue;
				}
				size_t offset = m_blocks[i].allocator.allocate(sizeInBytes);
				if (offset != CoalescingRangeAllocator::INVALID_OFFSET)
				{
					return { i, offset, sizeInBytes };
				}
			}

			if (newBlock == m_blocks.size())
			{
				m_blocks.push_back(Block());
			}
			Block& block = m_blocks[newBlock];
			size_t blockSize = std::max(BLOCK_SIZE_IN_BYTES, sizeInBytes);
			block.memory = createBlock(blockSize);
			block.allocator = CoalescingRangeAllocator(blockSize);
			return { newBlock, block.allocator.allocate(sizeInBytes), sizeInBytes };
		}

		//the range is handed out again once the frames that may still use it have finished
		void free(const AccelerationStructureRange& range)
		{
			m_pendingFree[m_frameSlot].push_back(range);
		}

		//once per frame, after the wait for the oldest frame in flight. Passes the memory of empty blocks to destroyBlock
		template<typename DestroyBlock>
		void startFrame(DestroyBlock&& destroyBlock)
		{
			m_frameSlot = (m_frameSlot + 1) % m_pendingFree.size();
			for (const AccelerationStructureRange& range : m_pendingFree[m_frameSlot])
			{
				Block& block = m_blocks[range.block];
				block.allocator.free(range.offsetInBytes, range.sizeInBytes);
				if (block.allocator.getFreeCount() == block.allocator.getCapacity())
				{
					destroyBlock(block.memory);
					block = Block();
				}
			}
			m_pendingFree[m_frameSlot].clear();
		}

		template<typename DestroyBlock>
		void destroyAllBlocks(DestroyBlock&& destroyBlock)
		{
			for (Block& block : m_blocks)
			{
				if (block.isUsed())
				{
					destroyBlock(block.memory);
				}
			}
			m_blocks.clear();
		}

		const BlockMemory& getBlockMemory(const AccelerationStructureRange& range) const { return m_blocks[range.block].memory; }

	private:
		struct Block
		{
			bool isUsed() const { return allocator.getCapacity() > 0; }

			BlockMemory memory;
			CoalescingRangeAllocator allocator;
		};

		Vector<Block> m_blocks;
		Vector<Vector<AccelerationStructureRange>> m_pendingFree; //one list for the current frame and each one in flight
		size_t m_frameSlot;
	};

	//of the one scratch buffer that all builds share. It grows when a build needs more, and shrinks when all builds of a while needed less
	class AccelerationStructureScratchSize
	{
	public:
		//more is only allocated for a single structure that needs it, other builds are split
		static constexpr size_t MAX_SHARED_SIZE_IN_BYTES = 64 * 1024 * 1024;
		static constexpr size_t STEP_IN_BYTES = 4 * 1024 * 1024;
		static constexpr size_t FRAMES_BEFORE_SHRINKING = 60;

		size_t get() const { return m_size; }

		//true when the buffer has to be replaced by one with the new size
		bool require(size_t largestBuildInBytes, size_t allBuildsInBytes)
		{
			//a refit may need no scratch memory at all, but there has to be a buffer
			size_t needed = align(std::max({ size_t(1), largestBuildInBytes, std::min(allBuildsInBytes, MAX_SHARED_SIZE_IN_BYTES) }), STEP_IN_BYTES);
			m_largestNeeded = std::max(m_largestNeeded, needed);
			if (needed <= m_size) return false;
			m_size = needed;
			return true;
		}

		//true when the buffer has to be released, the next build then creates a smaller one
		bool startFrame()
		{
			if (++m_frames < FRAMES_BEFORE_SHRINKING) return false;
			bool isTooLarge = std::max(m_largestNeeded, STEP_IN_BYTES) < m_size;
			m_size = isTooLarge ? 0 : m_size;
			m_largestNeeded = 0;
			m_frames = 0;
			return isTooLarge;
		}

	private:
		size_t m_size = 0;
		size_t m_largestNeeded = 0; //since the last check
		size_t m_frames = 0;
	};
}
