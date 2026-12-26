#pragma once

#include <Renderer/Shared/PoseSlotInternal.h>
#include <Common/CoalescingRangeAllocator.h>
#include <Common/CommonUtilities.h>
#include <Gfx/GfxTypes.h>
#include <vector>

namespace YAPT
{
	class CRenderer;
	class BufferImpl;

	//the skinned vertices of all pose slots, in pages that never move. A page's index stays the same as long as it exists
	class SkinnedVertexMemory
	{
	public:
		explicit SkinnedVertexMemory(CRenderer* renderer);
		~SkinnedVertexMemory();
		YAPT_NOCOPY(SkinnedVertexMemory);

		//submitting thread outside of render. Creates a page when no other one has room, false when that failed
		bool allocate(size_t dwordCount, SkinnedVertexRange& rangeOut);

		//both from the commit of the pose slots
		void free(const SkinnedVertexRange& range);
		void commitPages();

		//in render ahead of the commits, keeps one page
		void releaseEmptyPages();

		//as of the last commit, by page index, null handles for indices without a page
		const std::vector<BufferHandle>& getCommittedPages() const { return m_committedPages; }

	private:
		struct Page
		{
			BufferImpl* buffer = nullptr;
			CoalescingRangeAllocator allocator;
		};

		bool isEmpty(const Page& page) const;

		CRenderer* m_renderer;
		std::vector<Page> m_pages;
		std::vector<BufferHandle> m_committedPages;
	};
}
