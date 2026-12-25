#include <Gfx/Vk/ResourceManagerVk.h>
#include <Gfx/Vk/SubmissionThreadVk.h>
#include <Gfx/Vk/UploadHelperVk.h>
#include <Gfx/Vk/DownloadHelperVk.h>
#include <Gfx/Vk/ResourceHandlesVk.h>
#include <Gfx/Vk/ShaderModuleVk.h>
#include <Gfx/Vk/YaptToVkConversions.h>
#include <Gfx/Vk/AccelerationStructureBuilderVk.h>

#include <assert.h>
#include <cstring>
#include <string>
#define VMA_IMPLEMENTATION
#include "vk_mem_alloc.h"


namespace YAPT
{

	

	ResourceManagerVk::ResourceManagerVk(VkPhysicalDevice physicalDevice, VkInstance instance, const VkExtensions& extFuncs, SubmissionThreadVk& submissionThread, const QueueDefinitionVk& copyQueue, VkDevice device, size_t pipelineLength)
		:m_submissionThread(submissionThread),
		m_copyQueue(copyQueue),
		m_pipelineLength(pipelineLength),
		m_device(device),
		m_physicalDevice(physicalDevice),
		m_accStructBuilder(nullptr),
		m_primitiveMngr(device),
		m_extensionFuncs(extFuncs),
		m_preFrameUploads(nullptr),
		m_duringFrameUploads(nullptr),
		m_afterRenderDownloads(nullptr),
		m_destroyObjectsIndex(0)
	{
		//one frame more than the frame fences cover: the readback copies and their queue transitions are submitted
		//after a frame's own work and only the next frame waits for them
		m_pendingDestroyedObjects.resize(pipelineLength + 1);
		m_pendingFreeAlloc.resize(pipelineLength + 1);
		m_pendingDeletes.resize(pipelineLength + 1);
		vkGetPhysicalDeviceMemoryProperties(physicalDevice, &m_memoryProps);

		//init vma
		VmaVulkanFunctions vulkanFunctions = {};
		vulkanFunctions.vkGetInstanceProcAddr = &vkGetInstanceProcAddr;
		vulkanFunctions.vkGetDeviceProcAddr = &vkGetDeviceProcAddr;
		VmaAllocatorCreateInfo allocatorCreateInfo = {};
		allocatorCreateInfo.flags = VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT | VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
		allocatorCreateInfo.vulkanApiVersion = VK_API_VERSION_1_2;
		allocatorCreateInfo.physicalDevice = physicalDevice;
		allocatorCreateInfo.device = device;
		allocatorCreateInfo.instance = instance;
		allocatorCreateInfo.pVulkanFunctions = &vulkanFunctions;

		vmaCreateAllocator(&allocatorCreateInfo, &m_allocator);

		m_preFrameUploads = new UploadHelperVk(*this, submissionThread, size_t(DEFAULT_UPLOAD_HEAP_SIZE), pipelineLength);
		m_duringFrameUploads = new UploadHelperVk(*this, submissionThread, size_t(DEFAULT_UPLOAD_HEAP_SIZE), pipelineLength);
		m_afterRenderDownloads = new DownloadHelperVk(*this, submissionThread, pipelineLength, DEFAULT_MAX_DOWNLOADS_PER_FRAME);
		m_accStructBuilder = new AccelerationStructureBuilder(*this, physicalDevice);
		m_lastSignaledSemaphore = VK_NULL_HANDLE;

		
	}
	ResourceManagerVk::~ResourceManagerVk()
	{
		deinitialize();
		
	}

	void ResourceManagerVk::deinitialize()
	{
		delete m_preFrameUploads;
		m_preFrameUploads = nullptr;
		delete m_duringFrameUploads;
		m_duringFrameUploads = nullptr;
		delete m_afterRenderDownloads;
		m_afterRenderDownloads = nullptr;
		delete m_accStructBuilder;
		m_accStructBuilder = nullptr;

		m_primitiveMngr.destroyAllFences();

		//first, the destructors add the views to the lists below
		for (std::vector<DeferredDelete>& deletes : m_pendingDeletes)
		{
			deletes.clear();
		}

		for (std::vector<DestroyResourceEntry>& destroyList : m_pendingDestroyedObjects)
		{
			for (DestroyResourceEntry& entry : destroyList)
			{
				entry.cb(m_device, m_extensionFuncs, entry.data, VK_ALLOC_CB);
			}
			destroyList.clear();
		}

		for (std::vector<Allocation>& freeList : m_pendingFreeAlloc)
		{
			for (Allocation alloc : freeList)
			{
				vmaFreeMemory(m_allocator, alloc);
			}
			freeList.clear();
		}
		logLeakedAllocations();
		vmaDestroyAllocator(m_allocator);

	}

	void ResourceManagerVk::logLeakedAllocations()
	{
		VmaTotalStatistics stats;
		vmaCalculateStatistics(m_allocator, &stats);
		if (stats.total.statistics.allocationCount == 0)
		{
			return;
		}

		YAPT_LOG_ERROR("VMA: %u allocations (%llu bytes) still alive at shutdown:", stats.total.statistics.allocationCount, (unsigned long long)stats.total.statistics.allocationBytes);

		//the detailed stats json is the only way VMA lists individual allocations, dedicated ones included
		char* statsJson = nullptr;
		vmaBuildStatsString(m_allocator, &statsJson, VK_TRUE);
		auto readStringValue = [](const char* key, const char* begin, const char* end) -> std::string
		{
			const char* found = std::strstr(begin, key);
			if (found == nullptr || found >= end) return {};
			const char* valueBegin = std::strchr(found + std::strlen(key), '"');
			if (valueBegin == nullptr || valueBegin >= end) return {};
			const char* valueEnd = std::strchr(valueBegin + 1, '"');
			return valueEnd ? std::string(valueBegin + 1, valueEnd) : std::string();
		};
		for (const char* cursor = std::strstr(statsJson, "\"Type\": \""); cursor != nullptr; cursor = std::strstr(cursor + 1, "\"Type\": \""))
		{
			const char* objectEnd = std::strchr(cursor, '}');
			if (objectEnd == nullptr) break;
			std::string type = readStringValue("\"Type\":", cursor, objectEnd);
			if (type == "FREE") continue;
			std::string name = readStringValue("\"Name\":", cursor, objectEnd);
			const char* size = std::strstr(cursor, "\"Size\": ");
			YAPT_LOG_ERROR("  leaked %s %s, %llu bytes", type.c_str(), name.empty() ? "<unnamed>" : name.c_str(), (size && size < objectEnd) ? std::strtoull(size + 8, nullptr, 10) : 0ull);
		}
		vmaFreeStatsString(m_allocator, statsJson);
	}

	void ResourceManagerVk::prepare()
	{
		m_preFrameUploads->prepareNextUploadBatch();

		//hand the fences that were freed while still pending back to the allocator
		m_primitiveMngr.syncPendingFree();
		//runs outside of the lock, the destructors take it to destroy the views
		std::vector<DeferredDelete> deletes;
		{
			//the render thread destroys resources while this runs, so the slot is advanced under the same lock it is
			//flushed under, nothing can land in it in between
			std::unique_lock<std::mutex> lock(m_destroyObjectsLock);
			m_destroyObjectsIndex = (m_destroyObjectsIndex + 1) % m_pendingDestroyedObjects.size();

			std::vector<DestroyResourceEntry>& destroyList = m_pendingDestroyedObjects[m_destroyObjectsIndex];
			for (size_t i = 0; i < destroyList.size(); ++i)
			{
				destroyList[i].cb(m_device, m_extensionFuncs, destroyList[i].data, VK_ALLOC_CB);
			}
			destroyList.clear();

			std::vector<Allocation>& freeList = m_pendingFreeAlloc[m_destroyObjectsIndex];
			for (size_t k = 0; k < freeList.size(); ++k)
			{
				vmaFreeMemory(m_allocator, freeList[k]);
			}
			freeList.clear();

			deletes.swap(m_pendingDeletes[m_destroyObjectsIndex]);
		}
	}
	void ResourceManagerVk::flushPreFrameUploads(VkSemaphore semaphoreToWaitBeforeUploads)
	{

		m_lastSignaledSemaphore = semaphoreToWaitBeforeUploads;
		VkSemaphore signaledSemaphore;
		if (m_preFrameUploads->flushUploadBatch(&m_lastSignaledSemaphore, m_lastSignaledSemaphore != VK_NULL_HANDLE ? 1 : 0, signaledSemaphore))
		{
			m_lastSignaledSemaphore = signaledSemaphore;
		}
		m_duringFrameUploads->prepareNextUploadBatch();

	}
	void ResourceManagerVk::flushFrameUploads()
	{
		VkSemaphore signaledSemaphore;
		if (m_duringFrameUploads->flushUploadBatch(&m_lastSignaledSemaphore, m_lastSignaledSemaphore != VK_NULL_HANDLE ? 1 : 0, signaledSemaphore))
		{
			m_lastSignaledSemaphore = signaledSemaphore;
		}
	}

	void ResourceManagerVk::prepareDownloads()
	{
		m_afterRenderDownloads->prepareNextDownloadBatch();
	}

	void ResourceManagerVk::readback(ReadbackDefinitions& def, GpuDownloadStage stage, FenceHandle fenceToSignal)
	{
		switch (stage)
		{
		case YAPT::GpuDownloadStage::AFTER_RENDER:
		{
			//only taken over here, the copies read what the frame renders and can not be issued before that work has
			//been submitted
			m_afterRenderDownloads->queueDownloads(def, fenceToSignal);
			break;
		}
		default:
			assert(!"unknown download stage");
			break;
		}
	}

	bool ResourceManagerVk::hasPendingDownloads() const
	{
		return m_afterRenderDownloads->hasQueuedDownloads();
	}

	bool ResourceManagerVk::flushDownloads(VkSemaphore* semaphoresToWait, size_t semaphoresToWaitCount, VkSemaphore& signaledSemaphore)
	{
		return m_afterRenderDownloads->flushDownloadBatches(semaphoresToWait, semaphoresToWaitCount, signaledSemaphore);
	}

	FenceHandle ResourceManagerVk::acquireFence(FenceType type)
	{
		assert(type == FenceType::CPU_GPU_SYNC);
		return m_primitiveMngr.acquireFence();
	}

	FenceState ResourceManagerVk::getFenceState(FenceHandle handle)
	{
		return m_primitiveMngr.getFenceState(handle);
	}

	void ResourceManagerVk::freeFence(FenceHandle handle)
	{
		m_primitiveMngr.freeFence(handle);
	}


	void ResourceManagerVk::upload(VkBuffer handle, uint32_t owningQueueFamilyIndex, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
	{
		copyViaUploadHeap(handle, owningQueueFamilyIndex, offsetInBytes, sizeInBytes, data, heapType);
	}


	void ResourceManagerVk::upload(BufferHandleVk* handle, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
	{
		if (!handle->mappable)
		{
			copyViaUploadHeap(handle, offsetInBytes, sizeInBytes, data, heapType);
		}
		else
		{
			memcpy(handle->mappedMemory + offsetInBytes, data, sizeInBytes);
			unmapUpload(handle);
		}
	}
	void* ResourceManagerVk::mapUpload(BufferHandleVk* handle, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType)
	{
		if (!handle->mappable)
		{
			return mapCopyRangeFromUploadHeap(handle, offsetInBytes, sizeInBytes, heapType);
		}
		else
		{
			return handle->mappedMemory + offsetInBytes;
		}

	}

	void ResourceManagerVk::unmapUpload(BufferHandleVk* handle)
	{
		unmap(handle, 0, handle->buffDesc.sizeInBytes);
	}

	void ResourceManagerVk::unmap(BufferHandleVk* handle, size_t offsetInBytes, size_t sizeInBytes)
	{
		if (!handle->mappable)
		{
			//nothing of the resource itself was ever mapped, the data went through the upload heap
			return;
		}

		assert(offsetInBytes + sizeInBytes <= handle->buffDesc.sizeInBytes);

		flushMappedRange(handle->alloc, handle->buffDesc.memoryType, offsetInBytes, sizeInBytes);
		unmap(handle->alloc);
	}

	void* ResourceManagerVk::map(BufferHandleVk* handle, size_t offsetInBytes, size_t sizeInBytes)
	{
		if (!handle->mappable)
		{
			YAPT_LOG_WARNING("trying to map buffer memory that is not host visible");
			return nullptr;
		}

		assert(offsetInBytes + sizeInBytes <= handle->buffDesc.sizeInBytes);

		char* mapped = (char*)map(handle->alloc);
		if (mapped == nullptr)
		{
			return nullptr;
		}
		invalidateMappedRange(handle->alloc, handle->buffDesc.memoryType, offsetInBytes, sizeInBytes);
		return mapped + offsetInBytes;
	}

	void* ResourceManagerVk::map(TextureHandleVk* handle, uint32_t arraySliceOffset, uint32_t mipOffset)
	{
		if (!handle->mappable)
		{
			YAPT_LOG_WARNING("trying to map texture memory that is not host visible");
			return nullptr;
		}

		//only linearly tiled images have a subresource layout the cpu can make any sense of
		if (handle->createInfo.tiling != VK_IMAGE_TILING_LINEAR)
		{
			YAPT_LOG_WARNING("trying to map a texture that is not linearly tiled");
			return nullptr;
		}

		const VkSubresourceLayout subResourceLayout = getSubresourceLayout(handle, arraySliceOffset, mipOffset);

		char* mapped = (char*)map(handle->alloc);
		if (mapped == nullptr)
		{
			return nullptr;
		}
		invalidateMappedRange(handle->alloc, handle->texDesc.memoryType, subResourceLayout.offset, subResourceLayout.size);
		return mapped + subResourceLayout.offset;
	}

	void ResourceManagerVk::unmap(TextureHandleVk* handle, uint32_t arraySliceOffset, uint32_t mipOffset)
	{
		//mirrors the conditions under which map() actually mapped anything
		if (!handle->mappable || handle->createInfo.tiling != VK_IMAGE_TILING_LINEAR)
		{
			return;
		}

		const VkSubresourceLayout subResourceLayout = getSubresourceLayout(handle, arraySliceOffset, mipOffset);

		flushMappedRange(handle->alloc, handle->texDesc.memoryType, subResourceLayout.offset, subResourceLayout.size);
		unmap(handle->alloc);
	}

	TextureSubresourceLayout ResourceManagerVk::getMappedSubresourceLayout(TextureHandleVk* handle, uint32_t arraySliceOffset, uint32_t mipOffset)
	{
		TextureSubresourceLayout layout{};
		//mirrors the conditions under which map() actually maps anything
		if (!handle->mappable || handle->createInfo.tiling != VK_IMAGE_TILING_LINEAR)
		{
			return layout;
		}

		const VkSubresourceLayout subResourceLayout = getSubresourceLayout(handle, arraySliceOffset, mipOffset);
		layout.offsetInBytes = subResourceLayout.offset;
		layout.sizeInBytes = subResourceLayout.size;
		layout.rowPitchInBytes = subResourceLayout.rowPitch;
		layout.depthPitchInBytes = subResourceLayout.depthPitch;
		return layout;
	}

	VkSubresourceLayout ResourceManagerVk::getSubresourceLayout(TextureHandleVk* handle, uint32_t arraySliceOffset, uint32_t mipOffset)
	{
		assert(arraySliceOffset < handle->createInfo.arrayLayers);
		assert(mipOffset < handle->createInfo.mipLevels);

		//vkGetImageSubresourceLayout wants a single aspect
		const VkImageAspectFlags usageAspects = yaptUsageToAspectFlags(handle->texDesc.resourceUsage);
		VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
		if (usageAspects & VK_IMAGE_ASPECT_DEPTH_BIT)
		{
			aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
		}
		else if (usageAspects & VK_IMAGE_ASPECT_STENCIL_BIT)
		{
			aspect = VK_IMAGE_ASPECT_STENCIL_BIT;
		}

		VkImageSubresource subResource{};
		subResource.aspectMask = aspect;
		subResource.mipLevel = mipOffset;
		subResource.arrayLayer = arraySliceOffset;

		VkSubresourceLayout subResourceLayout;
		vkGetImageSubresourceLayout(m_device, handle->image, &subResource, &subResourceLayout);
		return subResourceLayout;
	}

	void ResourceManagerVk::invalidateMappedRange(Allocation alloc, MemoryType memoryType, VkDeviceSize offsetInBytes, VkDeviceSize sizeInBytes)
	{
		if (memoryType != MemoryType::CPU_MAPPABLE_READBACK)
		{
			return;
		}

		VkResult res = vmaInvalidateAllocation(m_allocator, alloc, offsetInBytes, sizeInBytes);
		assert(checkVkResult(res));
	}

	void ResourceManagerVk::flushMappedRange(Allocation alloc, MemoryType memoryType, VkDeviceSize offsetInBytes, VkDeviceSize sizeInBytes)
	{
		if (memoryType != MemoryType::CPU_MAPPABLE_UPLOAD)
		{
			return;
		}

		VkResult res = vmaFlushAllocation(m_allocator, alloc, offsetInBytes, sizeInBytes);
		assert(checkVkResult(res));
	}

	void ResourceManagerVk::upload(TextureHandleVk* image, size_t arraySliceOffset, size_t arraySliceCount, size_t mipOffset, size_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage)
	{

		if(!image->mappable)
		{
			copyViaUploadHeap(image, arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, heapType, afterUploadUsage);
		}
		else
		{
			YAPT_LOG_FATAL_ERROR("upload via direct map not yet implemented");
		}
	}

	void* ResourceManagerVk::mapCopyRangeFromUploadHeap(BufferHandleVk* buffer, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType)
	{
		switch (heapType)
		{
		case YAPT::GpuUploadStage::BEFORE_RENDER:
		{
			return m_preFrameUploads->mapCopyRangeForBufferData(buffer->buffer, buffer->owningQueueFamily, offsetInBytes, sizeInBytes);
			break;
		}
		case YAPT::GpuUploadStage::DURING_RENDER:
		{
			return m_duringFrameUploads->mapCopyRangeForBufferData(buffer->buffer, buffer->owningQueueFamily, offsetInBytes, sizeInBytes);
			break;
		}
		default:
			assert(!"unknown upload stage");
			break;
		}
		return nullptr;
	}

	void ResourceManagerVk::copyViaUploadHeap(VkBuffer handle, uint32_t owningFamilyIndex, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
	{
		switch (heapType)
		{
		case YAPT::GpuUploadStage::BEFORE_RENDER:
		{
			m_preFrameUploads->uploadDataForBuffer(handle, owningFamilyIndex, offsetInBytes, sizeInBytes, data);
			break;
		}
		case YAPT::GpuUploadStage::DURING_RENDER:
		{
			m_duringFrameUploads->uploadDataForBuffer(handle, owningFamilyIndex, offsetInBytes, sizeInBytes, data);
			break;
		}
		default:
			assert(!"unknown upload stage");
			break;
		}
	}

	void ResourceManagerVk::copyViaUploadHeap(BufferHandleVk* buffer, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
	{
		switch (heapType)
		{
		case YAPT::GpuUploadStage::BEFORE_RENDER:
		{
			m_preFrameUploads->uploadDataForBuffer(buffer, offsetInBytes, sizeInBytes, data);
			break;
		}
		case YAPT::GpuUploadStage::DURING_RENDER:
		{
			m_duringFrameUploads->uploadDataForBuffer(buffer, offsetInBytes, sizeInBytes, data);
			break;
		}
		default:
			assert(!"unknown upload stage");
			break;
		}
	}


	void ResourceManagerVk::copyViaUploadHeap(TextureHandleVk* image, size_t arraySliceOffset, size_t arraySliceCount, size_t mipOffset, size_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage)
	{

		switch (heapType)
		{
		case YAPT::GpuUploadStage::BEFORE_RENDER:
		{
			m_preFrameUploads->uploadDataForTexture(image, image->createInfo, arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, afterUploadUsage);
			break;
		}
		case YAPT::GpuUploadStage::DURING_RENDER:
		{
			m_duringFrameUploads->uploadDataForTexture(image, image->createInfo, arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, afterUploadUsage);
			break;
		}
		default:
			assert(!"unknown upload stage");
			break;
		}
	}
	 
	BufferHandleVk* ResourceManagerVk::createBuffer(const YAPT::BufferDesc& desc, const ResourceStateDescription& initialState, uint32_t owningQueueFamily, const char* name)
	{
		BufferHandleVk* buffHandle = new BufferHandleVk(*this);
		yaptBufferDescToVk(desc, buffHandle->createInfo);
#ifdef VK_DEBUGNAMES_ENABLE
		if (name)
		{
			buffHandle->name = std::string(name);
		}
#endif
		VmaAllocationCreateInfo createInfo{};
		createInfo.usage = VMA_MEMORY_USAGE_AUTO;
		createInfo.flags = desc.memoryType == MemoryType::DEFAULT ? 0 : VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		bool res = createBufferVk(buffHandle->createInfo, createInfo, owningQueueFamily, &buffHandle->buffer, &buffHandle->alloc, nullptr);
		if (res && name)
		{
			vmaSetAllocationName(m_allocator, buffHandle->alloc, name);
		}

		buffHandle->owningQueueFamily = owningQueueFamily;
		buffHandle->lastUsedStages = VK_PIPELINE_STAGE_NONE;
		buffHandle->mappable = desc.memoryType == MemoryType::DEFAULT ? false : true;
		buffHandle->buffDesc = desc;
		
		if (!res)
		{
			delete buffHandle;
			buffHandle = nullptr;
		}
		return buffHandle;
	}

	TextureHandleVk* ResourceManagerVk::createTexture(const YAPT::TextureDesc& desc, const ResourceStateDescription& initialState, uint32_t owningQueueFamily, const char* name)
	{
		TextureHandleVk* texHandle = new TextureHandleVk(*this);
		yaptTextureDescToVk(desc, texHandle->createInfo, desc.memoryType == MemoryType::CPU_MAPPABLE_READBACK);
		texHandle->currentLayouts.init(VK_IMAGE_LAYOUT_UNDEFINED, desc.depthOrSlices * desc.mips);
		texHandle->owningQueueFamily = owningQueueFamily;
		texHandle->lastUsedStages = VK_PIPELINE_STAGE_NONE;
		texHandle->mappable = desc.memoryType == MemoryType::DEFAULT ? false : true;
		texHandle->texDesc = desc;
#ifdef VK_DEBUGNAMES_ENABLE
		if (name)
		{
			texHandle->name = std::string(name);
		}
#endif

		VmaAllocationCreateInfo createInfo{};
		createInfo.usage = VMA_MEMORY_USAGE_AUTO;
		createInfo.flags = desc.memoryType == MemoryType::DEFAULT ? 0 : VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		bool res = createTextureVk(texHandle->createInfo, createInfo, owningQueueFamily, &texHandle->image, &texHandle->alloc, nullptr);
		if (res && name)
		{
			vmaSetAllocationName(m_allocator, texHandle->alloc, name);
		}
		if (!res)
		{
			delete texHandle;
			texHandle = nullptr;
		}

		return texHandle;
	}

	void ResourceManagerVk::destroyBuffer(BufferHandleVk* handle)
	{
		destroyBufferVk(handle->buffer, handle->alloc);
		deferredDelete(handle);
	}

	void ResourceManagerVk::destroyTexture(TextureHandleVk* handle)
	{
		destroyTextureVk(handle->image, handle->alloc);
		deferredDelete(handle);
	}

	bool ResourceManagerVk::createBufferVk(const VkBufferCreateInfo& desc, const VmaAllocationCreateInfo& allocInfo, uint32_t owningQueueFamily, VkBuffer* buffOut, Allocation* allocOut, VmaAllocationInfo* infoOut)
	{
		VkResult res = vmaCreateBuffer(m_allocator, &desc, &allocInfo, buffOut, allocOut, infoOut);
		return checkVkResult(res);
	}

	bool ResourceManagerVk::createTextureVk(const VkImageCreateInfo& desc, const VmaAllocationCreateInfo& allocInfo, uint32_t owningQueueFamily, VkImage* imageOut, Allocation* allocOut, VmaAllocationInfo* infoOut)
	{
		VkResult res = vmaCreateImage(m_allocator, &desc, &allocInfo, imageOut, allocOut, infoOut);
		return checkVkResult(res);
	}

	void* ResourceManagerVk::map(Allocation alloc)
	{
		if (alloc->IsPersistentMap())
		{
			return alloc->GetMappedData();
		}
		else
		{
			void* mapped = nullptr;
			VkResult res = vmaMapMemory(m_allocator, alloc, &mapped);
			assert(checkVkResult(res));
			return mapped;
		}
	}
	void ResourceManagerVk::unmap(Allocation alloc)
	{
		if (!alloc->IsPersistentMap())
		{
			vmaUnmapMemory(m_allocator, alloc);
		}
	}
	

	void ResourceManagerVk::destroyBufferVk(VkBuffer buff, Allocation alloc)
	{
		deferredDestroyVkResource(buff);
		deferredFreeAlloc(alloc);
	}

	void ResourceManagerVk::destroyTextureVk(VkImage image, Allocation alloc)
	{
		deferredDestroyVkResource(image);
		deferredFreeAlloc(alloc);
	}


	ShaderModuleVk* ResourceManagerVk::createShaderModule(const char* filepath, ShaderModuleType moduleType, const char* entryPoint, const ShaderModuleDefine* defines, size_t defineCount, const ShaderCompileOptions& options)
	{
		ShaderModuleVk* mod = new ShaderModuleVk();
		bool success = mod->compileFromHLSL(m_device, filepath, moduleType, entryPoint, defines, defineCount, options);
		assert(success);
		return mod;
	}
	void ResourceManagerVk::destroyShaderModule(ShaderModuleVk* m)
	{
		deferredDestroyVkResource(m->m_vkShaderModule);
		delete m;
	}

	CommandBufferPoolVk* ResourceManagerVk::createCommandBufferPool(size_t numberOfBuffersPerFrame, size_t queueId)
	{
		CommandBufferPoolVk* pool = new CommandBufferPoolVk(m_device);
		pool->initialize(m_pipelineLength, numberOfBuffersPerFrame, (uint32_t)queueId);

		
		return pool;
	}
	void ResourceManagerVk::destroyCommandBufferPool(CommandBufferPoolVk* pool)
	{
		pool->deinitialize();
		delete pool;
	}

}