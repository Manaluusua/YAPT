#pragma once


#include <Common/GrowingMultiProducerPendingList.h>
#include <Gfx/Vk/CopyHelperVk.h>
#include <Gfx/Vk/UploadHeapVk.h>
#include <map>
#include <Common/Vector.h>

namespace YAPT
{

	class UploadHelperVk : public CopyHelperVk
	{

	public:

		UploadHelperVk(ResourceManagerVk& resourceMngr, SubmissionThreadVk& submitThread, size_t heapSize, size_t numberOfPartitions);
		~UploadHelperVk();

		void* mapCopyRangeForBufferData(VkBuffer buffer, uint32_t owningQueueFamilyIndex, size_t offsetInBytes, size_t sizeInBytes);
		void uploadDataForBuffer(BufferHandleVk* buffer, size_t offsetInBytes, size_t sizeInBytes, const void* data);
		void uploadDataForBuffer(VkBuffer buffer, uint32_t owningQueueFamilyIndex, size_t offsetInBytes, size_t sizeInBytes, const void* data);

		void uploadDataForTexture(TextureHandleVk* image, const VkImageCreateInfo& resourceDesc, size_t arraySliceOffset, size_t arraySliceCount, size_t mipOffset, size_t mipCount, const TextureDataDefinition* textureDataDefinitions, const ResourceStateDescription& afterUploadUsage);

		void prepareNextUploadBatch();
		bool flushUploadBatch(VkSemaphore* semaphoresToWait, size_t semaphoresToWaitCount, VkSemaphore& signaledSemaphore);



	private:

		struct TextureUpload
		{
			Vector<VkBufferImageCopy> copyDescs;
			VkBuffer srcBuffer;
			TextureHandleVk* dstImage;
			VkImageLayout layoutAfterCopy;
		};

		struct BufferUpload
		{
			VkBufferCopy copyDesc;
			VkBuffer srcBuffer;
			VkBuffer dstBuffer;
			uint32_t dstBufferQueueFamilyIndex;
		};


		//returns false when the range overlaps one that was added after the last clear of m_copiedRanges
		bool addCopiedRange(VkBuffer buffer, VkDeviceSize begin, VkDeviceSize end);

		bool getHeapMemory(size_t sizeRequested, UploadHeapVk::UploadHeapAllocationInfo& info);
		void getHeapMemoryFromTemporaryHeap(size_t sizeRequested, UploadHeapVk::UploadHeapAllocationInfo& info);

		UploadHeapVk m_uploadHeap;
		GrowingMultiProducerPendingList<BufferUpload> m_pendingBufferUploads;
		GrowingMultiProducerPendingList<TextureUpload> m_pendingTextureUploads;
		GrowingMultiProducerPendingList<Allocation> m_pendingUnmaps;
		//(buffer, begin) -> end, the ranges never overlap
		std::map<std::pair<VkBuffer, VkDeviceSize>, VkDeviceSize> m_copiedRanges;
	};

}
