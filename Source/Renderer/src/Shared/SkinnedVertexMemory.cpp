#include <Renderer/Shared/SkinnedVertexMemory.h>
#include <Renderer/Shared/BufferImpl.h>
#include <Renderer/Shared/CRenderer.h>
#include <Common/Logger.h>
#include <algorithm>

namespace YAPT
{
	static constexpr size_t PAGE_SIZE_IN_DWORDS = 64 * 1024 * 1024 / sizeof(uint32_t);
	//byte offsets have to fit into 32 bits in the shaders
	static constexpr size_t MAX_RANGE_IN_DWORDS = size_t(1) << 29;

	SkinnedVertexMemory::SkinnedVertexMemory(CRenderer* renderer)
		:m_renderer(renderer)
	{

	}

	SkinnedVertexMemory::~SkinnedVertexMemory()
	{
		for (Page& page : m_pages)
		{
			if (page.buffer != nullptr)
			{
				page.buffer->Release();
			}
		}
	}

	bool SkinnedVertexMemory::allocate(size_t dwordCount, SkinnedVertexRange& rangeOut)
	{
		if (dwordCount > MAX_RANGE_IN_DWORDS)
		{
			YAPT_LOG_ERROR("A pose slot with %zu MB of skinned vertices is too large", dwordCount * sizeof(uint32_t) / (1024 * 1024));
			return false;
		}

		size_t pageIndex = 0;
		size_t offset = CoalescingRangeAllocator::INVALID_OFFSET;
		for (; pageIndex < m_pages.size(); ++pageIndex)
		{
			offset = m_pages[pageIndex].allocator.allocate(dwordCount);
			if (offset != CoalescingRangeAllocator::INVALID_OFFSET) break;
		}

		if (offset == CoalescingRangeAllocator::INVALID_OFFSET)
		{
			size_t pageSize = std::max(PAGE_SIZE_IN_DWORDS, dwordCount);
			Buffer* buffer = m_renderer->createBuffer("Skinned Vertices", RESOURCE_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT, pageSize * sizeof(uint32_t));
			if (buffer == nullptr) return false;

			pageIndex = 0;
			while (pageIndex < m_pages.size() && m_pages[pageIndex].buffer != nullptr)
			{
				++pageIndex;
			}
			if (pageIndex == m_pages.size())
			{
				m_pages.push_back(Page());
			}
			Page& page = m_pages[pageIndex];
			page.buffer = static_cast<BufferImpl*>(buffer);
			page.allocator = CoalescingRangeAllocator(pageSize);
			offset = page.allocator.allocate(dwordCount);
			YAPT_LOG_DEBUG("Created page %zu for skinned vertices, %zu MB", pageIndex, pageSize * sizeof(uint32_t) / (1024 * 1024));
		}

		rangeOut.page = uint32_t(pageIndex);
		rangeOut.pageBufferIndex = m_pages[pageIndex].buffer->getBindlessResourceArrayIndex();
		rangeOut.offset = uint32_t(offset);
		rangeOut.count = uint32_t(dwordCount);
		return true;
	}

	void SkinnedVertexMemory::free(const SkinnedVertexRange& range)
	{
		m_pages[range.page].allocator.free(range.offset, range.count);
	}

	void SkinnedVertexMemory::commitPages()
	{
		m_committedPages.resize(m_pages.size());
		for (size_t i = 0; i < m_pages.size(); ++i)
		{
			m_committedPages[i] = m_pages[i].buffer != nullptr ? m_pages[i].buffer->getResourceHandle() : YAPT_NULL_HANDLE;
		}
	}

	bool SkinnedVertexMemory::isEmpty(const Page& page) const
	{
		return page.allocator.getFreeCount() == page.allocator.getCapacity();
	}

	void SkinnedVertexMemory::releaseEmptyPages()
	{
		size_t pageCount = 0;
		for (const Page& page : m_pages)
		{
			pageCount += page.buffer != nullptr ? 1 : 0;
		}

		for (size_t i = m_pages.size(); i-- > 0 && pageCount > 1;)
		{
			Page& page = m_pages[i];
			if (page.buffer == nullptr || !isEmpty(page)) continue;

			page.buffer->Release();
			page.buffer = nullptr;
			page.allocator = CoalescingRangeAllocator();
			--pageCount;
			YAPT_LOG_DEBUG("Released page %zu for skinned vertices", i);
		}
	}
}
