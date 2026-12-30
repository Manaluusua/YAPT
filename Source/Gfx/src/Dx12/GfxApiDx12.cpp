#include <Gfx/GfxApi.h>
#include <Gfx/Utility/DXCUtility.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>
#include <algorithm>
#include <Gfx/Dx12/RendererDx12.h>
#include <Gfx/Dx12/ResourceManagerDx12.h>
#include <Gfx/Dx12/YaptToDx12Conversions.h>
#include <Gfx/Dx12/AccelerationStructureBuilderDx12.h>
#include <Gfx/Dx12/CommandListPoolerDx12.h>
#include <Gfx/Dx12/RenderGraphDx12.h>
#include <Gfx/Dx12/DescriptorHeapDx12.h>
#include <Gfx/Dx12/DescriptorSetLayoutDx12.h>
#include <Gfx/Dx12/PipelineLayoutDx12.h>
#include <Gfx/Dx12/SwapChainDx12.h>
#include <Gfx/Dx12/ComputePipelineStateDx12.h>
#include <Gfx/Dx12/GraphicsPipelineStateDx12.h>
#include <Gfx/Dx12/RaytracePipelineStateDx12.h>
#include <Gfx/Dx12/ShaderPipelineReflectionDx12.h>
#include <Gfx/Dx12/DescriptorSetPoolDx12.h>
#include <Gfx/Dx12/ShaderTableDx12.h>
#include <Gfx/Dx12/d3dx12.h>
#include <Math/Math.h>
#include <Common/CommonWindowsUtility.h>

namespace YAPT
{
	//the implementations behind GfxApiTable, reached only through the table
	namespace GfxBackend
	{
		void destroyGfxApiHandle(GfxApiHandle h)
		{
			delete native(h);
			delete h;
			unloadDxcModule();
		}

		SwapChainHandle createSwapChain(GfxApiHandle h, const WindowSurfaceDefinition& windowSurface)
		{
			return toHandle<SwapChainHandle>(native(h)->createSwapChain(windowSurface));
		}

		void destroySwapChain(GfxApiHandle h, SwapChainHandle sw)
		{
			native(h)->destroySwapChain(native(sw));
		}

		void present(GfxApiHandle h, SwapChainHandle swapChain)
		{
			native(h)->present(native(swapChain));
		}

		TextureHandle getTextureHandleToNextBackbuffer(GfxApiHandle h, SwapChainHandle swapChain)
		{
			return toHandle<TextureHandle>(native(swapChain)->acquireNextBackBuffer());
		}

		void prepare(GfxApiHandle h)
		{
			native(h)->prepare();
		}

		void renderBegin(GfxApiHandle h)
		{
			native(h)->renderBegin();
		}


		void executeBegin(GfxApiHandle h)
		{
			native(h)->executeBegin();
		}

		void executeEnd(GfxApiHandle h)
		{
			native(h)->executeEnd();
		}

		void waitForDeviceIdle(GfxApiHandle h)
		{
			native(h)->waitForAllFramesDone();
		}

		GfxApiConventions getApiConventions(GfxApiHandle h)
		{
			return GfxApiConventions{ false };
		}

		bool isInlineRaytracingSupported(GfxApiHandle h)
		{
			return native(h)->isInlineRaytracingSupported();
		}

		//Resources

		TextureHandle createTexture(GfxApiHandle h, const YAPT::TextureDesc& desc, const ResourceStateDescription& initialState, const char* name)
		{
			TextureHandleDx12* textureHandle = new TextureHandleDx12;
			textureDescToDx12ResourceDesc(desc, textureHandle->textureDesc);
			textureHandle->texDesc = desc;
			textureHandle->dimension = desc.dimension;
			textureHandle->heapType = yaptMemoryTypetoHeadType(desc.memoryType);

			if (textureHandle->isBufferBacked())
			{
				const UINT subresourceCount = textureHandle->getSubresourceCount();
				textureHandle->footprints.resize(subresourceCount);
				textureHandle->numRows.resize(subresourceCount);
				UINT64 totalSizeInBytes = 0;
				native(h)->getResourceManager().getDevice().GetCopyableFootprints(&textureHandle->textureDesc, 0, subresourceCount, 0, textureHandle->footprints.data(), textureHandle->numRows.data(), nullptr, &totalSizeInBytes);
				//the reported total ends at the last row's texels, pad it so every subresource spans whole row pitches as getMappedSubresourceLayout reports them
				for (UINT i = 0; i < subresourceCount; ++i)
				{
					const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint = textureHandle->footprints[i];
					const UINT64 paddedEnd = footprint.Offset + UINT64(footprint.Footprint.RowPitch) * textureHandle->numRows[i] * footprint.Footprint.Depth;
					totalSizeInBytes = std::max(totalSizeInBytes, paddedEnd);
				}

				const D3D12_RESOURCE_STATES stagingState = textureHandle->heapType == D3D12_HEAP_TYPE_READBACK ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_GENERIC_READ;
				textureHandle->lastSeenState.init(stagingState, 1);
				textureHandle->clearValue.Format = DXGI_FORMAT_UNKNOWN;

				CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(totalSizeInBytes);
				textureHandle->allocBlock = native(h)->getResourceManager().allocate(bufferDesc, textureHandle->heapType, stagingState, nullptr, IID_PPV_ARGS(&textureHandle->resource));
			}
			else
			{
				D3D12_RESOURCE_STATES state = yaptUsageToDx12ResourceStates(initialState.resourceUsage, initialState.accessFlags, initialState.shaderStagesUsedIn);
				//rely on state promotion if usage is copy dest
				if (state == D3D12_RESOURCE_STATE_COPY_DEST)
				{
					state = D3D12_RESOURCE_STATE_COMMON;
				}
				textureHandle->lastSeenState.init(state, desc.depthOrSlices * desc.mips);

				if (desc.useOptimizedClearValue)
				{
					//the view format, the resource itself may be typeless
					textureHandle->clearValue.Format = yaptToDx12Format(desc.format);
					if (desc.optimizedClearValue.type == ClearValue::_ClearValueType::DEPTH_STENCIL)
					{
						textureHandle->clearValue.DepthStencil.Depth = desc.optimizedClearValue.value.depthStencil.depth;
						textureHandle->clearValue.DepthStencil.Stencil = desc.optimizedClearValue.value.depthStencil.stencil;
					}
					else
					{
						memcpy(textureHandle->clearValue.Color, desc.optimizedClearValue.value.fvec, sizeof(float)*4);
					}
					
				}
				else
				{
					textureHandle->clearValue.Format = DXGI_FORMAT_UNKNOWN;
				}

				textureHandle->allocBlock = native(h)->getResourceManager().allocate(textureHandle->textureDesc, textureHandle->heapType, state, desc.useOptimizedClearValue ? &textureHandle->clearValue : nullptr, IID_PPV_ARGS(&textureHandle->resource));
			}

#ifdef DX12_DEBUGNAMES_ENABLE
			if (name)
			{
				std::wstring wString;
				stringToWString(name, wString);
				textureHandle->name = std::string(name);
				textureHandle->resource->SetName(wString.c_str());
			}

#endif

			return toHandle<TextureHandle>(textureHandle);
		}
		BufferHandle createBuffer(GfxApiHandle h, const YAPT::BufferDesc& desc, const ResourceStateDescription& initialState, const char* name)
		{
			BufferHandleDx12* bufferHandle = new BufferHandleDx12;
			bufferDescToDx12ResourceDesc(desc, bufferHandle->bufferDesc);
			bufferHandle->buffDesc = desc;
			bufferHandle->heapType = yaptMemoryTypetoHeadType(desc.memoryType);

			D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;//yaptUsageToDx12ResourceStates(initialState.resourceUsage, initialState.accessFlags, initialState.shaderStagesUsedIn);
			//readback heap resources have to be created in, and stay in, COPY_DEST
			if (bufferHandle->heapType == D3D12_HEAP_TYPE_READBACK)
			{
				state = D3D12_RESOURCE_STATE_COPY_DEST;
			}
			bufferHandle->lastSeenState.init(state, 1);


			D3D12_RESOURCE_DESC resDesc = bufferHandle->bufferDesc;
			resDesc.Width = (UINT)align(resDesc.Width, getMinimumAlignmentForBufferUsage(RESOURCE_USAGE_UNIFORM_BUFFER));
			bufferHandle->allocBlock = native(h)->getResourceManager().allocate(resDesc, bufferHandle->heapType, state, nullptr, IID_PPV_ARGS(&bufferHandle->resource));

#ifdef DX12_DEBUGNAMES_ENABLE
			if (name)
			{
				std::wstring wString;
				stringToWString(name, wString);
				bufferHandle->name = std::string(name);
				bufferHandle->resource->SetName(wString.c_str());
			}

#endif


			return toHandle<BufferHandle>(bufferHandle);
		}

		const TextureDesc& getDesc(GfxApiHandle h, TextureHandle handle)
		{
			return native(handle)->texDesc;
		}
		const BufferDesc& getDesc(GfxApiHandle h, BufferHandle handle)
		{
			return native(handle)->buffDesc;
		}

		void destroyTexture(GfxApiHandle h, TextureHandle handle)
		{
			ResourceManagerDx12& mngr = native(h)->getResourceManager();
			mngr.addToPendingDestructionList(native(handle)->allocBlock);
			mngr.addToPendingDestructionList(native(handle)->resource);
			mngr.deferredDelete(native(handle));
		}
		void destroyBuffer(GfxApiHandle h, BufferHandle handle)
		{
			ResourceManagerDx12& mngr = native(h)->getResourceManager();
			mngr.addToPendingDestructionList(native(handle)->allocBlock);
			mngr.addToPendingDestructionList(native(handle)->resource);
			mngr.deferredDelete(native(handle));
		}


		void uploadBuffer(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
		{
			native(h)->getResourceManager().upload(native(handle), offsetInBytes, sizeInBytes, data, heapType);
			
		}

	
		void uploadTexture(GfxApiHandle h, TextureHandle image, uint32_t arraySliceOffset, uint32_t arraySliceCount, uint32_t mipOffset, uint32_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage)
		{
			native(h)->getResourceManager().upload(native(image), arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, heapType, afterUploadUsage);
		}

		void* mapFromUploadStage(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType)
		{
			return native(h)->getResourceManager().mapForUpload(native(handle), offsetInBytes, sizeInBytes, heapType);
		}

		void unmapFromUploadStage(GfxApiHandle h, BufferHandle handle)
		{
			native(h)->getResourceManager().unmapForUpload(native(handle));
		}

		void* map(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes)
		{
			return native(h)->getResourceManager().map(native(handle), offsetInBytes, sizeInBytes);
		}
		void unmap(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes)
		{
			native(h)->getResourceManager().unmap(native(handle), offsetInBytes, sizeInBytes);
		}
		void* map(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			return native(h)->getResourceManager().map(native(handle), arraySliceOffset, mipOffset);
		}
		void unmap(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			native(h)->getResourceManager().unmap(native(handle), arraySliceOffset, mipOffset);
		}
		TextureSubresourceLayout getMappedSubresourceLayout(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			return native(h)->getResourceManager().getMappedSubresourceLayout(native(handle), arraySliceOffset, mipOffset);
		}

		FenceHandle acquireFence(GfxApiHandle h, FenceType type)
		{
			return native(h)->getResourceManager().acquireFence(type);
		}
		FenceState getFenceState(GfxApiHandle h, FenceHandle handle)
		{
			return native(h)->getResourceManager().getFenceState(handle);
		}
		void freeFence(GfxApiHandle h, FenceHandle handle)
		{
			native(h)->getResourceManager().freeFence(handle);
		}

		void readback(GfxApiHandle h, ReadbackDefinitions& def, GpuDownloadStage stage, FenceHandle fenceToSignal)
		{
			native(h)->getResourceManager().readback(def, stage, fenceToSignal);
		}

		void setGpuTimersEnabled(GfxApiHandle h, bool enabled)
		{
			native(h)->setGpuTimersEnabled(enabled);
		}
		GpuTimerId beginGpuTimer(GfxApiHandle h, CommandBufferHandle buff, const char* name)
		{
			return native(h)->beginGpuTimer(native(buff), name);
		}
		void endGpuTimer(GfxApiHandle h, CommandBufferHandle buff, GpuTimerId timer)
		{
			native(h)->endGpuTimer(native(buff), timer);
		}
		bool getCompletedGpuTimers(GfxApiHandle h, GpuTimerFrameResults& results)
		{
			return native(h)->getCompletedGpuTimers(results);
		}
		bool getGpuClockCalibration(GfxApiHandle h, GpuClockCalibration& calibration)
		{
			return native(h)->getGpuClockCalibration(calibration);
		}


		size_t getBufferMinimumAlignment(GfxApiHandle h, ResourceUsage resourceUsage)
		{
			return getMinimumAlignmentForBufferUsage(resourceUsage);
			
		}

		TextureViewHandle getTextureView(GfxApiHandle h, TextureHandle texHandle, const TextureViewDesc& desc)
		{
			TextureViewDesc d = desc;

			if (d.dimensions == ResourceDimension::UNDEFINED)
			{
				d.dimensions = native(texHandle)->dimension;
			}

			if (d.arraySliceCount == YAPT_TEXTURE_VIEW_DESC_ALL_SLICES)
			{
				d.arraySliceCount = native(texHandle)->textureDesc.DepthOrArraySize;
			}
			if (d.mipCount == YAPT_TEXTURE_VIEW_DESC_ALL_MIPS)
			{
				d.mipCount = native(texHandle)->textureDesc.MipLevels;
			}

			
			return toHandle<TextureViewHandle>(native(texHandle)->views.get(d));
		}
		BufferViewHandle getBufferView(GfxApiHandle h, BufferHandle bufHandle, const BufferViewDesc& desc)
		{
			BufferViewDesc d = desc;
			if (d.sizeInBytes == YAPT_BUFFER_WHOLE_RESOURCE)
			{
				assert(native(bufHandle)->bufferDesc.Width > desc.offsetInBytes);
				d.sizeInBytes = native(bufHandle)->bufferDesc.Width - desc.offsetInBytes;
			}

			if (d.structureStrideInBytes == YAPT_BUFFER_WHOLE_RESOURCE)
			{
				d.structureStrideInBytes = d.sizeInBytes;
			}
			return toHandle<BufferViewHandle>(native(bufHandle)->views.get(d));
		}

		void allocateBottomLevelAccelerationStructures(GfxApiHandle h, const BottomLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, BottomLevelAccelerationStructureHandle* blasArrayOut)
		{
			native(h)->getAccelerationStructureBuilder().allocateBottomLevelAccelerationStructures(definitions, numberOfDefinitions, nativeArray(blasArrayOut));
		}
		 
		void buildBottomLevelAccelerationStructures(GfxApiHandle h, CommandBufferHandle buff, const BottomLevelAccelerationStructureBuild* builds, size_t numberOfBuilds)
		{
			native(h)->getAccelerationStructureBuilder().buildBottomLevelAccelerationStructures(native(buff)->cmdList, builds, numberOfBuilds);
		}
		void destroyBottomLevelAccelerationStructures(GfxApiHandle h, BottomLevelAccelerationStructureHandle* structures, size_t numberOfStructures)
		{
			native(h)->getAccelerationStructureBuilder().destroyBottomLevelAccelerationStructures(nativeArray(structures), numberOfStructures);
		}
		
		

		TopLevelAccelerationStructureHandle allocateTopLevelAccelerationStructure(GfxApiHandle h, size_t maxInstanceCount)
		{
			return toHandle<TopLevelAccelerationStructureHandle>(native(h)->getAccelerationStructureBuilder().allocateTopLevelAccelerationStructure(maxInstanceCount));
		}
		void setTopLevelAccelerationStructureInstances(GfxApiHandle h, TopLevelAccelerationStructureHandle tlas, size_t firstInstance, const AccelerationStructureInstanceDefinition* definitions, size_t count)
		{
			native(h)->getAccelerationStructureBuilder().setTopLevelAccelerationStructureInstances(native(tlas), firstInstance, definitions, count);
		}
		void buildTopLevelAccelerationStructure(GfxApiHandle h, CommandBufferHandle buff, TopLevelAccelerationStructureHandle tlas, size_t instanceCount)
		{
			native(h)->getAccelerationStructureBuilder().buildTopLevelAccelerationStructure(native(buff)->cmdList, native(tlas), instanceCount);
		}
		void destroyTopLevelAccelerationStructures(GfxApiHandle h, TopLevelAccelerationStructureHandle* structures, size_t numberOfStructures)
		{
			native(h)->getAccelerationStructureBuilder().destroyTopLevelAccelerationStructures(nativeArray(structures), numberOfStructures);
		}

		DescriptorSetLayoutHandle createDescriptorSetLayout(GfxApiHandle h, const DescriptorSetLayoutBinding* bindings, size_t numberOfBindings, DescriptorSetLayoutFlags flags)
		{
			return toHandle<DescriptorSetLayoutHandle>(new DescriptorSetLayoutDx12(bindings, numberOfBindings, flags));
		}
		void destroyDescriptorSetLayout(GfxApiHandle h, DescriptorSetLayoutHandle layout)
		{
			native(layout)->Release();
		}

		PipelineLayoutHandle createPipelineLayout(GfxApiHandle h, const PipelineLayoutDescription& desc)
		{
			PipelineLayoutDx12* layout = new PipelineLayoutDx12(native(h), nativeArray(desc.descSetLayouts), desc.numberOfDescSetLayouts, desc.pushConstantSizeInBytes);
			return toHandle<PipelineLayoutHandle>(layout);
		}
		void destroyPipelineLayout(GfxApiHandle h, PipelineLayoutHandle layout)
		{
			native(layout)->Release();
		}

		SamplerHandle createSampler(GfxApiHandle h, const SamplerDescription& desc)
		{
			SamplerDx12* s = new SamplerDx12;
			yaptSamplerDescriptionToDx12(desc, s->samplerDesc);
			return toHandle<SamplerHandle>(s);
		}
		void destroySampler(GfxApiHandle h, SamplerHandle sampler)
		{
			delete native(sampler);
		}

		ShaderModuleHandle createShaderModuleFromFile(GfxApiHandle h, const char* filepath, ShaderModuleType moduleType, const char* entryPoint, const ShaderModuleDefine* defines, size_t defineCount, const ShaderCompileOptions& options)
		{
			return toHandle<ShaderModuleHandle>(native(h)->getResourceManager().createShaderModule(filepath, moduleType, entryPoint, defines, defineCount, options));
		}
		void destroyShaderModule(GfxApiHandle h, ShaderModuleHandle m)
		{
			native(h)->getResourceManager().destroyShaderModule(native(m));
		}

		size_t getQueueId(GfxApiHandle h, QueueType type)
		{
			return 0;
		}


		CommandBufferPoolHandle createCommandBufferPool(GfxApiHandle h, size_t numberOfBuffersPerFrame, size_t queueId, const char* name)
		{
			CommandListPoolerDx12* pooler = native(h)->createCommandListPooler();
			pooler->initialize(D3D12_COMMAND_LIST_TYPE_DIRECT, numberOfBuffersPerFrame);
			return toHandle<CommandBufferPoolHandle>(pooler);
		}
		void destroyCommandBufferPool(GfxApiHandle h, CommandBufferPoolHandle pool)
		{
			native(h)->destroyCommandListPooler(native(pool));
		}

		void resetCommandPool(GfxApiHandle h, CommandBufferPoolHandle pool)
		{
			//NO OP on dx12
		}

		CommandBufferHandle startRecording(GfxApiHandle h, CommandBufferPoolHandle grp, size_t bufferIndex)
		{
			RCPtr<ID3D12CommandAllocator>& allocator = native(grp)->getAllocator(bufferIndex);
			RCPtr<GraphicsCommandListDx12>& cmdList = native(grp)->getCommandList(bufferIndex);
			CommandBufferHandleDx12* handle = native(grp)->getHandle(bufferIndex);

			checkForDxError(allocator->Reset());
			checkForDxError(cmdList->Reset(allocator.get(), NULL));

			
			ID3D12DescriptorHeap* heaps[] = { native(h)->getResourceManager().getSamplerDescHeap()->getNativeHeap() , native(h)->getResourceManager().getNonSamplerDescHeap()->getNativeHeap() };

			cmdList->SetDescriptorHeaps((UINT)countOf(heaps), heaps);
			

			handle->cmdList = cmdList;
			handle->boundLayout = nullptr;
			handle->boundPSO = nullptr;
			handle->boundPsoType = CommandBufferHandleDx12::None;

			return toHandle<CommandBufferHandle>(handle);
		}
		void stopRecording(GfxApiHandle h, CommandBufferHandle buff)
		{
			checkForDxError(native(buff)->cmdList->Close());
		}

		void submitCommandBuffers(GfxApiHandle h, CommandBufferHandle* buffers, size_t numberOfBuffers)
		{
			native(h)->submitCommandLists(nativeArray(buffers), numberOfBuffers);
		}

		ComputePipelineStateHandle createComputePipelineState(GfxApiHandle h, const ComputePipelineStateDesc& desc)
		{
			return toHandle<ComputePipelineStateHandle>(new ComputePipelineStateDx12(native(h)->getResourceManager(), desc));
		}
		void destroyComputePipelineState(GfxApiHandle h, ComputePipelineStateHandle state)
		{
			delete native(state);
		}

		GraphicsPipelineStateHandle createGraphicsPipelineState(GfxApiHandle h, const GraphicsPipelineStateDesc& desc)
		{
			return toHandle<GraphicsPipelineStateHandle>(new GraphicsPipelineStateDx12(native(h)->getResourceManager(), desc));
		}
		void destroyGraphicsPipelineState(GfxApiHandle h, GraphicsPipelineStateHandle state)
		{
			delete native(state);
		}

		RaytracePipelineStateHandle createRaytracePipelineState(GfxApiHandle h, const RaytracePipelineStateDesc& desc)
		{
			return toHandle<RaytracePipelineStateHandle>(new RaytracePipelineStateDx12(native(h)->getResourceManager(), desc));
		}
		void destroyRaytracePipelineState(GfxApiHandle h, RaytracePipelineStateHandle state)
		{
			delete native(state);
		}

		DescriptorSetPoolHandle createDescriptorSetPool(GfxApiHandle h, DescriptorSetLayoutHandle layout, size_t numberOfDescriptorSets)
		{
			return toHandle<DescriptorSetPoolHandle>(native(h)->getResourceManager().createDescriptorSetPool(native(layout), numberOfDescriptorSets));
		}
		void destroyDescriptorSetPool(GfxApiHandle h, DescriptorSetPoolHandle pool)
		{
			native(h)->getResourceManager().destroyDescriptorSetPool(native(pool));
		}


		DescriptorSetHandle getDescriptorSet(GfxApiHandle h, DescriptorSetPoolHandle pool, size_t descSetIndex)
		{
			return toHandle<DescriptorSetHandle>(native(pool)->getDescriptorSet(descSetIndex));
			
		}

		void useDescriptorSet(GfxApiHandle h, DescriptorSetHandle handle)
		{
			native(handle)->pool->useDescriptorSet(native(handle));
		}

		void freeDescriptorSet(GfxApiHandle h, DescriptorSetHandle handle)
		{
			native(handle)->pool->freeDescriptorSet(native(handle));
		}
		bool isDescriptorSetUnused(GfxApiHandle h, DescriptorSetHandle handle)
		{
			return native(handle)->pool->isDescriptorSetUnused(native(handle));
		}
		 
		 
		void updateDescriptorSet(GfxApiHandle h, DescriptorSetHandle handle, const DescriptorSetUpdate* updates, size_t updateCount)
		{
			native(handle)->pool->updateDescriptorSet(native(handle), updates, updateCount);
		}

		void setVertexBuffers(GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle* vertexBuffers, size_t numberOfBuffers, size_t bindingPointOffset)
		{
			assert(numberOfBuffers < 16);
			D3D12_VERTEX_BUFFER_VIEW vertexBuffersDx12[16];

			assert(native(buff)->boundPsoType == CommandBufferHandleDx12::Graphics);
			GraphicsPipelineStateDx12* graphicsPso = static_cast<GraphicsPipelineStateDx12*>(native(buff)->boundPSO);

			for (UINT i = 0; i < numberOfBuffers; ++i)
			{
				D3D12_VERTEX_BUFFER_VIEW& viewDx12 = vertexBuffersDx12[i];
				BufferViewDx12* yaptView = native(vertexBuffers[i]);

				viewDx12.BufferLocation = yaptView->resource->GetGPUVirtualAddress() + yaptView->desc.offsetInBytes;
				viewDx12.SizeInBytes = (UINT)yaptView->desc.sizeInBytes;
				viewDx12.StrideInBytes = (UINT)graphicsPso->getStrideForVertexBuffer(i + bindingPointOffset);
			}

			native(buff)->cmdList->IASetVertexBuffers((UINT)bindingPointOffset, (UINT)numberOfBuffers, vertexBuffersDx12);

		}
		void setIndexBuffer(GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle indexBuffer)
		{
			D3D12_INDEX_BUFFER_VIEW view;
			view.BufferLocation = native(indexBuffer)->resource->GetGPUVirtualAddress() + native(indexBuffer)->desc.offsetInBytes;
			view.Format = yaptToDx12Format(native(indexBuffer)->desc.nonStructuredFormat);
			view.SizeInBytes = (UINT)native(indexBuffer)->desc.sizeInBytes;

			native(buff)->cmdList->IASetIndexBuffer(&view);
		}

		ShaderTableHandle createShaderTable(GfxApiHandle h, RaytracePipelineStateHandle pso, size_t numberOfRayGenShaders, size_t numberOfMissShaders, size_t numberOfHitGroups)
		{
			return toHandle<ShaderTableHandle>(new ShaderTableDx12(native(h)->getResourceManager(), native(pso), numberOfRayGenShaders, numberOfMissShaders, numberOfHitGroups));
		}
		void destroyShaderTable(GfxApiHandle h, ShaderTableHandle shaderTable)
		{
			delete native(shaderTable);
		}


		void setShaderTableEntries(GfxApiHandle h, ShaderTableHandle shaderTable,
			const ShaderTableEntry* rayGenBindings, size_t numberOfRayGenBindings,
			const ShaderTableEntry* missBindings, size_t numberOfMissBindings,
			const ShaderTableEntry* hitGroupBindings, size_t numberOfHitGroupBindings)
		{
			native(shaderTable)->commit(rayGenBindings, numberOfRayGenBindings, missBindings, numberOfMissBindings, hitGroupBindings, numberOfHitGroupBindings);
		}
		RenderGraph* createRenderGraph(GfxApiHandle h)
		{
			return new RenderGraphDx12(h);
		}

		void destroyRenderGraph(GfxApiHandle h, RenderGraph* graph)
		{
			delete graph;
		}

		ShaderPipelineReflection* createShaderPipelineReflection(GfxApiHandle h, ShaderModuleHandle* shaderModules, size_t shaderModuleCount)
		{
			return new ShaderPipelineReflectionDx12(shaderModules, shaderModuleCount);
		}
		void destroyShaderPipelineReflection(GfxApiHandle h, ShaderPipelineReflection* refl)
		{
			delete refl;
		}


		void setGraphicsPipelineState(GfxApiHandle h, CommandBufferHandle buff, GraphicsPipelineStateHandle pso)
		{
			native(pso)->bind(native(buff));

		}
		void setComputePipelineState(GfxApiHandle h, CommandBufferHandle buff, ComputePipelineStateHandle pso)
		{
			native(pso)->bind(native(buff));

		}
		void setRaytracePipelineState(GfxApiHandle h, CommandBufferHandle buff, RaytracePipelineStateHandle pso)
		{
			native(pso)->bind(native(buff));

		}

		void bindDescriptorSets(GfxApiHandle h, CommandBufferHandle buff, BindingPoint bindingPoint, PipelineLayoutHandle layout, const DescriptorSetHandle* bindings, size_t firstBindingOffset, size_t numberOfBindings, size_t* dynamicOffsets, size_t numberOfDynamicOffsets)
		{
			native(buff)->boundLayout->bindRootParameters(native(buff)->cmdList, nativeArray(bindings), firstBindingOffset, numberOfBindings,  dynamicOffsets, numberOfDynamicOffsets, bindingPoint != BindingPoint::BINDING_POINT_GRAPHICS);
		}

		void pushConstants(GfxApiHandle h, CommandBufferHandle buff, BindingPoint bindingPoint, PipelineLayoutHandle layout, uint32_t offsetInBytes, uint32_t sizeInBytes, const void* data)
		{
			native(layout)->pushConstants(native(buff)->cmdList, offsetInBytes, sizeInBytes, data, bindingPoint != BindingPoint::BINDING_POINT_GRAPHICS);
		}

		void setViewports(GfxApiHandle h, CommandBufferHandle buff, const ViewPort* viewports, uint32_t count)
		{
			assert(count <= D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE);
			D3D12_VIEWPORT dx12Viewports[D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
			for (uint32_t i = 0; i < count; ++i)
			{
				yaptViewportToDx12(viewports[i], dx12Viewports[i]);
			}
			native(buff)->cmdList->RSSetViewports(count, dx12Viewports);
		}
		void setScissors(GfxApiHandle h, CommandBufferHandle buff, const ScissorRect* scissors, uint32_t count)
		{
			assert(count <= D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE);
			D3D12_RECT dx12Scissors[D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
			for (uint32_t i = 0; i < count; ++i)
			{
				yaptScissorToDx12(scissors[i], dx12Scissors[i]);
			}
			native(buff)->cmdList->RSSetScissorRects(count, dx12Scissors);
		}
		void setBlendConstants(GfxApiHandle h, CommandBufferHandle buff, const float* blendConstants)
		{
			native(buff)->cmdList->OMSetBlendFactor(blendConstants);
		}
		void setStencilReference(GfxApiHandle h, CommandBufferHandle buff, uint32_t reference)
		{
			native(buff)->cmdList->OMSetStencilRef(reference);
		}

		void dispatch(GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z)
		{
			native(buff)->cmdList->Dispatch(x, y, z);
		}
		static_assert(sizeof(DispatchIndirectArguments) == sizeof(D3D12_DISPATCH_ARGUMENTS), "DispatchIndirectArguments must match D3D12_DISPATCH_ARGUMENTS");
		void dispatchIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes)
		{
			assert(argumentBuffer != YAPT_NULL_HANDLE);
			assert((argumentOffsetInBytes % 4) == 0);
			native(buff)->cmdList->ExecuteIndirect(native(h)->getDispatchCommandSignature(), 1, native(argumentBuffer)->resource.get(), argumentOffsetInBytes, nullptr, 0);
		}
		void dispatchRays(GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z, ShaderTableHandle shaderTable)
		{
			D3D12_DISPATCH_RAYS_DESC rayDesc = {};

			rayDesc.Width = (UINT)x;
			rayDesc.Height = (UINT)y;
			rayDesc.Depth = (UINT)z;
			

			rayDesc.RayGenerationShaderRecord.StartAddress = native(shaderTable)->getRayGenShaderTableGpuBaseAddress();
			rayDesc.RayGenerationShaderRecord.SizeInBytes = native(shaderTable)->getRayGenShaderSectionSizeInBytes();

			rayDesc.MissShaderTable.StartAddress = native(shaderTable)->getMissShaderTableGpuBaseAddress();
			rayDesc.MissShaderTable.SizeInBytes = native(shaderTable)->getMissShaderSectionSizeInBytes();
			rayDesc.MissShaderTable.StrideInBytes = native(shaderTable)->getMissShaderEntryMaxAlignedSizeInBytes();
			
			
			rayDesc.HitGroupTable.StartAddress = native(shaderTable)->getHitGroupShaderTableGpuBaseAddress();
			rayDesc.HitGroupTable.SizeInBytes = native(shaderTable)->getHitGroupSectionSizeInBytes();
			rayDesc.HitGroupTable.StrideInBytes = native(shaderTable)->getHitGroupEntryMaxAlignedSizeInBytes();
			

			native(buff)->cmdList->DispatchRays(&rayDesc);
		
		}
		void draw(GfxApiHandle h, CommandBufferHandle buff, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
		{
			native(buff)->cmdList->DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
		}
		void drawIndexed(GfxApiHandle h, CommandBufferHandle buff, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance)
		{
			native(buff)->cmdList->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
		}

		static_assert(sizeof(DrawIndirectArguments) == sizeof(D3D12_DRAW_ARGUMENTS), "DrawIndirectArguments must match D3D12_DRAW_ARGUMENTS");
		static_assert(sizeof(DrawIndexedIndirectArguments) == sizeof(D3D12_DRAW_INDEXED_ARGUMENTS), "DrawIndexedIndirectArguments must match D3D12_DRAW_INDEXED_ARGUMENTS");

		static void executeIndirectDraw(GfxApiHandle h, CommandBufferHandle buff, bool indexed, size_t argumentSize, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount,
			uint32_t strideInBytes, BufferHandle countBuffer, size_t countOffsetInBytes)
		{
			assert(argumentBuffer != YAPT_NULL_HANDLE);
			assert(strideInBytes >= argumentSize && (strideInBytes % 4) == 0);
			assert((argumentOffsetInBytes % 4) == 0 && (countOffsetInBytes % 4) == 0);

			ID3D12CommandSignature* signature = native(h)->getDrawCommandSignature(indexed, strideInBytes);
			if (signature == nullptr)
			{
				return;
			}

			ID3D12Resource* countResource = countBuffer != YAPT_NULL_HANDLE ? native(countBuffer)->resource.get() : nullptr;
			native(buff)->cmdList->ExecuteIndirect(signature, maxDrawCount, native(argumentBuffer)->resource.get(), argumentOffsetInBytes, countResource, countOffsetInBytes);
		}

		void drawIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount,
			uint32_t strideInBytes, BufferHandle countBuffer, size_t countOffsetInBytes)
		{
			executeIndirectDraw(h, buff, false, sizeof(DrawIndirectArguments), argumentBuffer, argumentOffsetInBytes, maxDrawCount, strideInBytes, countBuffer, countOffsetInBytes);
		}
		void drawIndexedIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount,
			uint32_t strideInBytes, BufferHandle countBuffer, size_t countOffsetInBytes)
		{
			executeIndirectDraw(h, buff, true, sizeof(DrawIndexedIndirectArguments), argumentBuffer, argumentOffsetInBytes, maxDrawCount, strideInBytes, countBuffer, countOffsetInBytes);
		}

		const TextureDesc& getTextureDesc(GfxApiHandle h, TextureHandle handle) { return getDesc(h, handle); }
		const BufferDesc& getBufferDesc(GfxApiHandle h, BufferHandle handle) { return getDesc(h, handle); }
		void* mapBuffer(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes) { return map(h, handle, offsetInBytes, sizeInBytes); }
		void unmapBuffer(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes) { unmap(h, handle, offsetInBytes, sizeInBytes); }
		void* mapTexture(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset) { return map(h, handle, arraySliceOffset, mipOffset); }
		void unmapTexture(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset) { unmap(h, handle, arraySliceOffset, mipOffset); }

		GfxApiTable createTable()
		{
			GfxApiTable table{};
#define GFX_API_FUNCTION(returnType, name, parameters, arguments) table.name = &name;
#include <Gfx/GfxApiFunctions.inl>
#undef GFX_API_FUNCTION
			return table;
		}

		const GfxApiTable s_table = createTable();
	}
}

YAPT::GfxApiHandle yaptCreateGfxApi(uint32_t apiVersion, uint32_t tableSize, const YAPT::GfxApiInitConfig& config)
{
	if (apiVersion != YAPT::GFX_API_VERSION || tableSize != sizeof(YAPT::GfxApiTable))
	{
		YAPT_LOG_ERROR("Gfx backend was built for api version %u (table size %zu), the caller expects version %u (table size %u)", YAPT::GFX_API_VERSION, sizeof(YAPT::GfxApiTable), apiVersion, tableSize);
		return nullptr;
	}

	if (!YAPT::loadDxcModule())
	{
		return nullptr;
	}

	YAPT::RendererDx12* renderer = new YAPT::RendererDx12(config);
	if (!renderer->initialize())
	{
		delete renderer;
		YAPT::unloadDxcModule();
		return nullptr;
	}
	return new YAPT::GfxApiHandle_T{ &YAPT::GfxBackend::s_table, renderer };
}

