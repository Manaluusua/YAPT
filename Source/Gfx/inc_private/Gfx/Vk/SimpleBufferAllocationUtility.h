#pragma once

#include <Gfx/GfxApi.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <assert.h>

namespace YAPT
{
	class ResourceManagerVk;
	struct SimpleBufferAllocationUtility
	{
		SimpleBufferAllocationUtility()
			:buffer(VK_NULL_HANDLE),
			deviceMemory(VK_NULL_HANDLE),
			deviceAddress(NULL)
		{
		}

		//Simple Buffer Allocation Utility
		//ownMemory: shares no memory block with other resources, so its memory is returned as soon as it is destroyed
		void alloc(ResourceManagerVk& mngr, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags memoryPropertyBits, bool ownMemory = false);
		void dealloc(ResourceManagerVk& mngr);


		VkBuffer buffer;
		Allocation deviceMemory;
		VkDeviceAddress deviceAddress;
		VkMemoryRequirements memoryRequirements;
	};

}