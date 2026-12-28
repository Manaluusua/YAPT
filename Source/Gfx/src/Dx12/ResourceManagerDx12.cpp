#include <Gfx/Dx12/ResourceManagerDx12.h>
#include <Gfx/Dx12/DescriptorHeapDx12.h>
#include <Gfx/Dx12/ShaderUtilityDx12.h>
#include <Gfx/Dx12/Dx12MiscUtils.h>
#include <Gfx/Dx12/d3dx12.h>
#include <Gfx/Dx12/UploadHelperDx12.h>
#include <Gfx/Dx12/DownloadHelperDx12.h>
#include <Gfx/Dx12/DescriptorHeapAllocatorDx12.h>
#include <Gfx/Dx12/DescriptorSetPoolDx12.h>
#include <Common/CommonWindowsUtility.h>
#include <Gfx/Utility/DXCUtility.h>
#include <assert.h>
#include <D3D12MemAlloc.h>

namespace YAPT
{
	

	ResourceManagerDx12::ResourceManagerDx12(ID3D12Device5& device, IDXGIAdapter& adapter, size_t pipelineLength)
		:m_device(device),
		m_adapter(adapter),
		m_preFrameUploads(nullptr),
		m_duringFrameUploads(nullptr),
		m_afterRenderDownloads(nullptr),
		m_primitiveMngr(device),
		m_pipelineLength(pipelineLength)
	{
		
	}
	ResourceManagerDx12::~ResourceManagerDx12()
	{
		deinitialize();
		
	}

	bool ResourceManagerDx12::initialize(SubmissionThreadDx12* submissionThread, size_t assetUploadHeapSize, size_t renderUploadHeapSize)
	{
		m_submissionThread = submissionThread;

		{
			D3D12MA::ALLOCATOR_DESC desc = {};
			desc.Flags = D3D12MA::ALLOCATOR_FLAG_DEFAULT_POOLS_NOT_ZEROED;
			desc.pDevice = &m_device;
			desc.pAdapter = &m_adapter;


			if (FAILED(D3D12MA::CreateAllocator(&desc, &m_memoryAllocator)))
			{
				return false;
			}
		}

		//temporary upload buffers are added in the frame that still uses them
		const size_t framesToKeep = m_pipelineLength + 2;
		m_pendingDestroyedObjects.resize(framesToKeep);
		m_pendingFreedAllocations.resize(framesToKeep);
		m_pendingDeletes.resize(framesToKeep);
		m_destroyPendingListIndex = 0;

		m_preFrameUploads = new UploadHelperDx12(*this, submissionThread, assetUploadHeapSize, m_pipelineLength);
		m_duringFrameUploads = new UploadHelperDx12(*this, submissionThread, renderUploadHeapSize, m_pipelineLength);
		m_afterRenderDownloads = new DownloadHelperDx12(*this, submissionThread, m_pipelineLength);

		m_nonSamplerDescHeapAllocator = new DescriptorHeapAllocatorDx12(*this, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, DEFAULT_DESCRIPTORHEAP_SIZE_NONSAMPLER);
		m_samplerDescHeapAllocator = new DescriptorHeapAllocatorDx12(*this, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, DEFAULT_DESCRIPTORHEAP_SIZE_SAMPLER);

		return true;
	}

	void ResourceManagerDx12::deinitialize()
	{
		if (m_nonSamplerDescHeapAllocator)
		{
			delete m_nonSamplerDescHeapAllocator;
			m_nonSamplerDescHeapAllocator = nullptr;
		}

		if (m_samplerDescHeapAllocator)
		{
			delete m_samplerDescHeapAllocator;
			m_samplerDescHeapAllocator = nullptr;
		}
		
		if (m_preFrameUploads)
		{
			delete m_preFrameUploads;
			m_preFrameUploads = nullptr;
		}
		if (m_duringFrameUploads)
		{
			delete m_duringFrameUploads;
			m_duringFrameUploads = nullptr;
		}
		if (m_afterRenderDownloads)
		{
			delete m_afterRenderDownloads;
			m_afterRenderDownloads = nullptr;
		}

		m_primitiveMngr.destroyAllFences();

		m_pendingDeletes.clear();
		m_pendingDestroyedObjects.clear();
		for (size_t i = 0; i < m_pendingFreedAllocations.size(); ++i)
		{
			for (size_t k = 0; k < m_pendingFreedAllocations[i].size(); ++k)
			{
				deallocate(m_pendingFreedAllocations[i][k]);
			}
		}
		m_pendingFreedAllocations.clear();
	}

	DescriptorHeapDx12* ResourceManagerDx12::createDescriptorHeap(D3D12_DESCRIPTOR_HEAP_TYPE type, size_t descriptorCount)
	{
		D3D12_DESCRIPTOR_HEAP_FLAGS flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		if (type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV || type == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)
		{
			flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		}

		return new DescriptorHeapDx12(*this, type, descriptorCount, flags);
	}

	Allocation* ResourceManagerDx12::allocate(const D3D12_RESOURCE_DESC& resourceDesc, D3D12_HEAP_TYPE heapType, D3D12_RESOURCE_STATES initialState, const D3D12_CLEAR_VALUE* pOptimizedClearValue, REFIID riidResource, void** ppvResource, bool ownMemory)
	{
		D3D12MA::ALLOCATION_DESC allocdesc = D3D12MA::CALLOCATION_DESC{ heapType, ownMemory ? D3D12MA::ALLOCATION_FLAG_COMMITTED : D3D12MA::ALLOCATION_FLAG_NONE };
		D3D12MA::Allocation* allocation = nullptr;
		checkHResult(m_memoryAllocator->CreateResource(
			&allocdesc,
			&resourceDesc,
			initialState,
			pOptimizedClearValue,
			&allocation,
			riidResource,
			ppvResource
		));
		return allocation;
	}

	void ResourceManagerDx12::deallocate(Allocation* a)
	{
		a->Release();
	}


	void ResourceManagerDx12::releaseDescriptorHeap(DescriptorHeapDx12* heap)
	{
		ID3D12Object* r = heap->m_descHeap.get();
		addToPendingDestructionList(&r, 1);
		delete heap;
	}

	DescriptorSetPoolDx12* ResourceManagerDx12::createDescriptorSetPool(const DescriptorSetLayoutDx12* layout, size_t numberOfDescriptorSets)
	{
		return new DescriptorSetPoolDx12(*this, layout, m_nonSamplerDescHeapAllocator, m_samplerDescHeapAllocator, numberOfDescriptorSets);
	}
	void ResourceManagerDx12::destroyDescriptorSetPool(DescriptorSetPoolDx12* pool)
	{
		delete pool;
	}

	void ResourceManagerDx12::upload(BufferHandleDx12* handle, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
	{
		if (handle->heapType == D3D12_HEAP_TYPE_DEFAULT)
		{
			copyViaUploadHeap(handle->resource, offsetInBytes, sizeInBytes, data, heapType);
		}
		else if (handle->heapType == D3D12_HEAP_TYPE_UPLOAD)
		{
			uint8_t* ptr = (uint8_t*)handle->map();
			assert(ptr != nullptr);
			memcpy(ptr + offsetInBytes, data, sizeInBytes);
			handle->unmap();
		}
		else
		{
			YAPT_LOG_FATAL_ERROR("Map for given heaptype not supported");
		}
	}
	void* ResourceManagerDx12::mapForUpload(BufferHandleDx12* handle, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType)
	{
		if (handle->heapType == D3D12_HEAP_TYPE_DEFAULT)
		{
			return mapCopyRangeFromUploadHeap(handle->resource, offsetInBytes, sizeInBytes, heapType);
		}
		else if (handle->heapType == D3D12_HEAP_TYPE_UPLOAD)
		{
			uint8_t* ptr = (uint8_t*)handle->map();
			return ptr + offsetInBytes;
		}
		else
		{
			YAPT_LOG_FATAL_ERROR("Map for given heaptype not yet implemented");
			return nullptr;
		}
	}

	void ResourceManagerDx12::unmapForUpload(BufferHandleDx12* handle)
	{
		if (handle->heapType == D3D12_HEAP_TYPE_UPLOAD)
		{
			handle->unmap();
		}
	}

	static void* mapResourceRange(ID3D12Resource* resource, D3D12_HEAP_TYPE heapType, size_t beginInBytes, size_t endInBytes)
	{
		D3D12_RANGE readRange = { 0, 0 };
		if (heapType == D3D12_HEAP_TYPE_READBACK)
		{
			readRange = { beginInBytes, endInBytes };
		}

		void* mapped = nullptr;
		if (FAILED(resource->Map(0, &readRange, &mapped)))
		{
			YAPT_LOG_ERROR("failed to map resource");
			return nullptr;
		}
		return mapped;
	}

	static void unmapResourceRange(ID3D12Resource* resource, D3D12_HEAP_TYPE heapType, size_t beginInBytes, size_t endInBytes)
	{
		D3D12_RANGE writtenRange = { 0, 0 };
		if (heapType == D3D12_HEAP_TYPE_UPLOAD)
		{
			writtenRange = { beginInBytes, endInBytes };
		}
		resource->Unmap(0, &writtenRange);
	}

	void* ResourceManagerDx12::map(BufferHandleDx12* handle, size_t offsetInBytes, size_t sizeInBytes)
	{
		if (handle->heapType == D3D12_HEAP_TYPE_DEFAULT)
		{
			YAPT_LOG_WARNING("trying to map buffer memory that is not host visible");
			return nullptr;
		}

		assert(offsetInBytes + sizeInBytes <= handle->bufferDesc.Width);

		char* mapped = (char*)mapResourceRange(handle->resource, handle->heapType, offsetInBytes, offsetInBytes + sizeInBytes);
		if (mapped == nullptr)
		{
			return nullptr;
		}
		return mapped + offsetInBytes;
	}

	void ResourceManagerDx12::unmap(BufferHandleDx12* handle, size_t offsetInBytes, size_t sizeInBytes)
	{
		//mirrors the conditions under which map() actually mapped anything
		if (handle->heapType == D3D12_HEAP_TYPE_DEFAULT)
		{
			return;
		}

		assert(offsetInBytes + sizeInBytes <= handle->bufferDesc.Width);
		unmapResourceRange(handle->resource, handle->heapType, offsetInBytes, offsetInBytes + sizeInBytes);
	}

	void* ResourceManagerDx12::map(TextureHandleDx12* handle, uint32_t arraySliceOffset, uint32_t mipOffset)
	{
		if (!handle->isBufferBacked())
		{
			YAPT_LOG_WARNING("trying to map texture memory that is not host visible");
			return nullptr;
		}

		const TextureSubresourceLayout layout = getMappedSubresourceLayout(handle, arraySliceOffset, mipOffset);

		char* mapped = (char*)mapResourceRange(handle->resource, handle->heapType, layout.offsetInBytes, layout.offsetInBytes + layout.sizeInBytes);
		if (mapped == nullptr)
		{
			return nullptr;
		}
		return mapped + layout.offsetInBytes;
	}

	void ResourceManagerDx12::unmap(TextureHandleDx12* handle, uint32_t arraySliceOffset, uint32_t mipOffset)
	{
		if (!handle->isBufferBacked())
		{
			return;
		}

		const TextureSubresourceLayout layout = getMappedSubresourceLayout(handle, arraySliceOffset, mipOffset);
		unmapResourceRange(handle->resource, handle->heapType, layout.offsetInBytes, layout.offsetInBytes + layout.sizeInBytes);
	}

	TextureSubresourceLayout ResourceManagerDx12::getMappedSubresourceLayout(TextureHandleDx12* handle, uint32_t arraySliceOffset, uint32_t mipOffset)
	{
		TextureSubresourceLayout layout{};
		if (!handle->isBufferBacked())
		{
			return layout;
		}

		assert(mipOffset < handle->textureDesc.MipLevels);
		const UINT subresource = handle->getSubresourceIndex(arraySliceOffset, mipOffset);
		assert(subresource < handle->footprints.size());

		const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint = handle->footprints[subresource];
		layout.offsetInBytes = footprint.Offset;
		layout.rowPitchInBytes = footprint.Footprint.RowPitch;
		layout.depthPitchInBytes = size_t(footprint.Footprint.RowPitch) * handle->numRows[subresource];
		layout.sizeInBytes = layout.depthPitchInBytes * footprint.Footprint.Depth;
		return layout;
	}

	void ResourceManagerDx12::readback(ReadbackDefinitions& def, GpuDownloadStage stage, FenceHandle fenceToSignal)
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

	bool ResourceManagerDx12::hasPendingDownloads() const
	{
		return m_afterRenderDownloads->hasQueuedDownloads();
	}

	void ResourceManagerDx12::flushDownloads(size_t frameIndex)
	{
		m_afterRenderDownloads->flushDownloadBatches(frameIndex);
	}

	FenceHandle ResourceManagerDx12::acquireFence(FenceType type)
	{
		assert(type == FenceType::CPU_GPU_SYNC);
		return m_primitiveMngr.acquireFence();
	}

	FenceState ResourceManagerDx12::getFenceState(FenceHandle handle)
	{
		return m_primitiveMngr.getFenceState(handle);
	}

	void ResourceManagerDx12::freeFence(FenceHandle handle)
	{
		m_primitiveMngr.freeFence(handle);
	}

	void ResourceManagerDx12::upload(TextureHandleDx12* image, size_t arraySliceOffset, size_t arraySliceCount, size_t mipOffset, size_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage)
	{
		if (image->heapType == D3D12_HEAP_TYPE_DEFAULT)
		{
			copyViaUploadHeap(image->resource, image->textureDesc, arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, heapType, afterUploadUsage);
		}
		else
		{
			YAPT_LOG_FATAL_ERROR("Map for given heaptype not yet implemented");
		}
	}


	void* ResourceManagerDx12::mapCopyRangeFromUploadHeap(ID3D12Resource* buffer, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType)
	{
		switch (heapType)
		{
		case YAPT::GpuUploadStage::BEFORE_RENDER:
		{
			return m_preFrameUploads->mapCopyRangeForBufferData(buffer, offsetInBytes, sizeInBytes);
			break;
		}
		case YAPT::GpuUploadStage::DURING_RENDER:
		{
			return m_duringFrameUploads->mapCopyRangeForBufferData(buffer, offsetInBytes, sizeInBytes);
			break;
		}
		default:
			assert(!"unknown upload stage");
			break;
		}
		return nullptr;
	}

	void ResourceManagerDx12::copyViaUploadHeap(ID3D12Resource* buffer, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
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


	void ResourceManagerDx12::copyViaUploadHeap(ID3D12Resource* texture, const D3D12_RESOURCE_DESC& resourceDesc, size_t arraySliceOffset, size_t arraySliceCount, size_t mipOffset, size_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage)
	{
		switch (heapType)
		{
		case YAPT::GpuUploadStage::BEFORE_RENDER:
		{
			m_preFrameUploads->uploadDataForTexture(texture, resourceDesc, arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, afterUploadUsage);
			break;
		}
		case YAPT::GpuUploadStage::DURING_RENDER:
		{
			m_duringFrameUploads->uploadDataForTexture(texture, resourceDesc, arraySliceOffset, arraySliceCount, mipOffset, mipCount,  textureDataDefinitions, afterUploadUsage);
			break;
		}
		default:
			assert(!"unknown upload stage");
			break;
		}
	}

	void ResourceManagerDx12::addToPendingDestructionList(ID3D12Object** objects, size_t objCount)
	{
		//This can cause high contention, should consider less locking approach later on...
		std::unique_lock<std::mutex> lock(m_destroyObjectsMutex);
		for (size_t i = 0; i < objCount; ++i)
		{
			m_pendingDestroyedObjects[m_destroyPendingListIndex].push_back(objects[i]);
		}
		
	}

	void ResourceManagerDx12::addToPendingDestructionList(Allocation** allocs, size_t allocCount)
	{
		std::unique_lock<std::mutex> lock(m_destroyObjectsMutex);
		for (size_t i = 0; i < allocCount; ++i)
		{
			m_pendingFreedAllocations[m_destroyPendingListIndex].push_back(allocs[i]);
		}
	}

	size_t ResourceManagerDx12::getFrameNumber() const
	{ 
		return m_frameNumber; 
	}


	DescriptorHeapDx12* ResourceManagerDx12::getNonSamplerDescHeap() const
	{ 
		return m_nonSamplerDescHeapAllocator->getHeap(); 
	}
	DescriptorHeapDx12* ResourceManagerDx12::getSamplerDescHeap() const
	{ 
		return m_samplerDescHeapAllocator->getHeap();
	}

	


	void ResourceManagerDx12::prepare()
	{

		m_preFrameUploads->prepareNextUploadBatch();

		//hand the fences that were freed while still pending back to the allocator
		m_primitiveMngr.syncPendingFree();

		{
			std::unique_lock<std::mutex> lock(m_destroyObjectsMutex);
			m_destroyPendingListIndex = (m_destroyPendingListIndex + 1) % m_pendingDestroyedObjects.size();;
			m_pendingDeletes[m_destroyPendingListIndex].clear();
			m_pendingDestroyedObjects[m_destroyPendingListIndex].clear();

			for (size_t i = 0; i < m_pendingFreedAllocations[m_destroyPendingListIndex].size(); ++i)
			{
				deallocate(m_pendingFreedAllocations[m_destroyPendingListIndex][i]);
			}
			m_pendingFreedAllocations[m_destroyPendingListIndex].clear();
		}

		
	}

	void ResourceManagerDx12::uploadPreFrameData(FenceValueDx12* fencesToWait, size_t fenceCount, size_t queueIndex)
	{
		m_preFrameUploads->flushUploadBatch(fencesToWait, fenceCount, queueIndex);
		
		m_duringFrameUploads->prepareNextUploadBatch();

		m_frameNumber = m_duringFrameUploads->getFenceHelper().getCurrentFrameCount();

		if (m_frameNumber >= m_pipelineLength)
		{
			m_nonSamplerDescHeapAllocator->flushReleasedRanges(m_frameNumber - m_pipelineLength);
			m_samplerDescHeapAllocator->flushReleasedRanges(m_frameNumber - m_pipelineLength);;
		}

	}

	void ResourceManagerDx12::uploadFrameData(FenceValueDx12* fencesToWait, size_t fenceCount, size_t queueIndex)
	{
		m_duringFrameUploads->flushUploadBatch(fencesToWait, fenceCount, queueIndex);
	}

	void ResourceManagerDx12::issueWaitForLatestUploads(SubmissionThreadDx12& submissionThread, SubmissionThreadDx12::CommandQueueType queueType, size_t queueIndex)
	{
		ID3D12Fence* fence1 = m_preFrameUploads->getFenceHelper().getFenceForFrame(m_preFrameUploads->getFenceHelper().getCurrentFrameCount() - 1);
		ID3D12Fence* fence2 = m_duringFrameUploads->getFenceHelper().getFenceForFrame(m_duringFrameUploads->getFenceHelper().getCurrentFrameCount() - 1);

		FenceValueDx12 fenceStates[] =
		{
			{ fence1, m_preFrameUploads->getFenceHelper().getCurrentFrameCount() - 1 },
			{ fence2, m_duringFrameUploads->getFenceHelper().getCurrentFrameCount() - 1 }
		};


		submissionThread.wait(queueType, queueIndex, fenceStates, 2);
		
	}

	ShaderModuleDx12* ResourceManagerDx12::createShaderModule(const char* filepath, ShaderModuleType moduleType, const char* entryPoint, const ShaderModuleDefine* defines, size_t defineCount, const ShaderCompileOptions& options)
	{

		const static LPCWSTR extraCompilerParams[] =
		{
			{L"-HV 2021"}
		};

		ShaderModuleDx12* mod = new ShaderModuleDx12;

		std::wstring profileWStr;

		std::wstring filePathWStr;
		std::wstring entryPointWStr;

		shaderTypeToProfile(moduleType, options.shaderModelMinor, profileWStr);
		stringToWString(filepath, filePathWStr);
		stringToWString(entryPoint, entryPointWStr);

		Vector<DxcDefine> definesDxc;
		Vector<std::wstring> defineWstr;
		size_t defineCountFinal = defineCount + 1;

		definesDxc.resize(defineCountFinal);
		defineWstr.resize(defineCount * 2);

		for (size_t i = 0; i < defineCount; ++i)
		{
			stringToWString(defines[i].name, defineWstr[i * 2]);

			definesDxc[i].Name = defineWstr[i * 2].c_str();
			if (defines[i].value != nullptr)
			{
				stringToWString(defines[i].value, defineWstr[i * 2 + 1]);
				definesDxc[i].Value = defineWstr[i * 2 + 1].c_str();
			}
		}

		definesDxc.back().Name = L"DX12";
		definesDxc.back().Value = L"1";
		

		mod->type = moduleType;
		mod->shaderBlob = compileFromFile(profileWStr.data(), moduleType == ShaderModuleType::LIBRARY_MODULE ? L"" : entryPointWStr.data(), filePathWStr.data(), definesDxc.data(), (UINT32)defineCountFinal, extraCompilerParams, countOf(extraCompilerParams), options);
		if (mod->shaderBlob.get())
		{
			readReflectionData(mod->shaderBlob.get(), entryPoint, mod->reflection);
		}

		return mod;
	}
	void ResourceManagerDx12::destroyShaderModule(ShaderModuleDx12* m)
	{
		delete m;
	}

}