#pragma once

#include <Gfx/Vk/CommonVk.h>
#include <Gfx/GfxTypes.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Common/Vector.h>
#include <atomic>

namespace YAPT
{
	//a fence other threads poll. vkQueueSubmit needs exclusive access to the VkFence, so it must not be touched from being handed to
	//the submission thread until submitted is set
	struct FenceVk
	{
		VkFence fence = VK_NULL_HANDLE;
		std::atomic<bool> submitted = false;
	};

	class RingSyncUtility
	{
	public:
		RingSyncUtility();
		~RingSyncUtility();

		void initialize(VkDevice device, size_t numberOfEntries, bool createFences, bool createSemaphores);
		void deinitialize();

		void nextFrame();
		void waitForNextFrame();

		void markThisFrameSyncDataIssued();

		VkFence getFenceForThisFrame() const;
		VkSemaphore getSemaphoreForThisFrame() const;

		VkFence getFenceForFrameIndex(size_t index) const;
		VkSemaphore getSemaphoreForFrameIndex(size_t index) const;

		VkFence getFenceForFrameNumber(size_t frameNumber) const;
		VkSemaphore getSemaphoreForFrameNumber(size_t frameNumber) const;

		size_t getFrameCount() const { return m_tickCount; }
		size_t getFrameIndex() const { return m_entryDataIndex; }
		size_t getFrameIndexForFrameNumber(size_t frameNumber) const { return frameNumber % getFramesInFlight(); }

		size_t getFramesInFlight() const { return m_syncData.size(); }

	private:

		struct EntryData
		{
			VkFence fence;
			VkSemaphore semaphore;
			bool fenceWaitPending;
		};
		VkDevice m_device;
		Vector<EntryData> m_syncData;
		size_t m_tickCount;
		size_t m_entryDataIndex;
	};
}