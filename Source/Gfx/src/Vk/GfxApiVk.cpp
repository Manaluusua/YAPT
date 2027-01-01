#include <Gfx/GfxApi.h>
#include <Gfx/Utility/DXCUtility.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Gfx/Vk/RendererVk.h>
#include <Gfx/VK/ResourceManagerVk.h>
#include <Gfx/Vk/YaptToVkConversions.h>
#include <Gfx/Vk/ResourceHandlesVk.h>
#include <Gfx/Vk/ShaderPipelineReflectionVk.h>
#include <Gfx/Vk/RenderGraphVk.h>
#include <Gfx/Vk/ComputePipelineStateVk.h>
#include <Gfx/Vk/GraphicsPipelineStateVk.h>
#include <Gfx/Vk/RaytracePipelineStateVk.h>
#include <Gfx/Vk/CommandBufferPoolVk.h>
#include <Gfx/Vk/DescriptorSetLayoutVk.h>
#include <Gfx/Vk/DescriptorSetPoolVk.h>
#include <Gfx/Vk/DescriptorSetVk.h>
#include <Gfx/Vk/SwapChainVk.h>
#include <Gfx/Vk/ShaderTableVk.h>
#include <Gfx/Vk/AccelerationStructureBuilderVk.h>
#include <Gfx/Vk/AccelerationStructuresVk.h>
#include <Math/Math.h>
#include <unordered_map>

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

		ResourceFormat getSwapChainImageFormat(SwapChainHandle swapChain)
		{
			return native(swapChain)->getSelectedFormat();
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
			native(swapChain)->acquireNextFrame();
			return toHandle<TextureHandle>(native(swapChain)->getTextureHandleCurrentFrame());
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
			return GfxApiConventions{ true };
		}

		//devices without the rayQuery feature are never picked
		bool isInlineRaytracingSupported(GfxApiHandle h)
		{
			return true;
		}

		//Resources

		TextureHandle createTexture(GfxApiHandle h, const TextureDesc& desc, const ResourceStateDescription& initialState, const char* name)
		{
			return toHandle<TextureHandle>(native(h)->getResourceManager()->createTexture(desc, initialState, native(h)->getGraphicsQueue().queueFamilyIndex, name));
		}
		BufferHandle createBuffer(GfxApiHandle h, const BufferDesc& desc, const ResourceStateDescription& initialState, const char* name)
		{
			return toHandle<BufferHandle>(native(h)->getResourceManager()->createBuffer(desc, initialState, native(h)->getGraphicsQueue().queueFamilyIndex, name));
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
			native(h)->getResourceManager()->destroyTexture(native(handle));
		}
		void destroyBuffer(GfxApiHandle h, BufferHandle handle)
		{
			native(h)->getResourceManager()->destroyBuffer(native(handle));
		}

		void uploadBuffer(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType)
		{
			native(h)->getResourceManager()->upload(native(handle), offsetInBytes, sizeInBytes, data, heapType);
			
		}

		void* map(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes)
		{
			return native(h)->getResourceManager()->map(native(handle), offsetInBytes, sizeInBytes);
		}
		void unmap(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes)
		{
			native(h)->getResourceManager()->unmap(native(handle), offsetInBytes, sizeInBytes);
		}
		void* map(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			return native(h)->getResourceManager()->map(native(handle), arraySliceOffset, mipOffset);
		}
		void unmap(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			native(h)->getResourceManager()->unmap(native(handle), arraySliceOffset, mipOffset);
		}
		TextureSubresourceLayout getMappedSubresourceLayout(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			return native(h)->getResourceManager()->getMappedSubresourceLayout(native(handle), arraySliceOffset, mipOffset);
		}

		void* mapFromUploadStage(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType)
		{
			return native(h)->getResourceManager()->mapUpload(native(handle), offsetInBytes, sizeInBytes, heapType);
		}

		void unmapFromUploadStage(GfxApiHandle h, BufferHandle handle)
		{
			native(h)->getResourceManager()->unmapUpload(native(handle));
		}

		void uploadTexture(GfxApiHandle h, TextureHandle image, uint32_t arraySliceOffset, uint32_t arraySliceCount, uint32_t mipOffset, uint32_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage)
		{
			native(h)->getResourceManager()->upload(native(image), arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, heapType, afterUploadUsage);
		}

		FenceHandle acquireFence(GfxApiHandle h, FenceType type)
		{
			return native(h)->getResourceManager()->acquireFence(type);
		}

		FenceState getFenceState(GfxApiHandle h, FenceHandle handle)
		{
			return native(h)->getResourceManager()->getFenceState(handle);
		}
		void freeFence(GfxApiHandle h, FenceHandle handle)
		{
			native(h)->getResourceManager()->freeFence(handle);
		}

		void readback(GfxApiHandle h, ReadbackDefinitions& def, GpuDownloadStage stage, FenceHandle fenceToSignal)
		{
			native(h)->getResourceManager()->readback(def, stage, fenceToSignal);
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
			
			const VkPhysicalDeviceProperties2& props = native(h)->getPhysicalDeviceInfo().deviceProperties2;
			const VkDeviceSize minStorageAlignment = props.properties.limits.minStorageBufferOffsetAlignment;
			const VkDeviceSize minUniformAlignment = props.properties.limits.minUniformBufferOffsetAlignment;

			VkDeviceSize alignment = 1;

			if ((resourceUsage & ResourceUsageBits::RESOURCE_USAGE_UNIFORM_BUFFER) != 0 ||
				(resourceUsage & ResourceUsageBits::RESOURCE_USAGE_UNIFORM_TEXEL_BUFFER) != 0)
			{
				alignment = max(alignment, minUniformAlignment);
			}

			if ((resourceUsage & ResourceUsageBits::RESOURCE_USAGE_STORAGE_BUFFER) != 0 ||
				(resourceUsage & ResourceUsageBits::RESOURCE_USAGE_STORAGE_TEXEL_BUFFER) != 0)
			{
				alignment = max(alignment, minStorageAlignment);
			}


			return alignment;
		}

		TextureViewHandle getTextureView(GfxApiHandle h, TextureHandle texHandle, const TextureViewDesc& desc)
		{
			TextureViewDesc d = desc;

			if (d.dimensions == ResourceDimension::UNDEFINED)
			{
				d.dimensions = native(texHandle)->texDesc.dimension;
			}

			if (d.arraySliceCount == YAPT_TEXTURE_VIEW_DESC_ALL_SLICES)
			{
				d.arraySliceCount = native(texHandle)->createInfo.arrayLayers;
			}
			if (d.mipCount == YAPT_TEXTURE_VIEW_DESC_ALL_MIPS)
			{
				d.mipCount = native(texHandle)->createInfo.mipLevels;
			}

			assert(desc.format != ResourceFormat::UNKNOWN);


			return toHandle<TextureViewHandle>(native(texHandle)->views.get(d));
		}

		BufferViewHandle getBufferView(GfxApiHandle h, BufferHandle bufHandle, const BufferViewDesc& desc)
		{
			BufferViewDesc d = desc;
			if (d.sizeInBytes == YAPT_BUFFER_WHOLE_RESOURCE)
			{
				d.sizeInBytes = native(bufHandle)->createInfo.size;
			}

			if (d.structureStrideInBytes == YAPT_BUFFER_WHOLE_RESOURCE)
			{
				d.structureStrideInBytes = native(bufHandle)->createInfo.size;
			}

			return toHandle<BufferViewHandle>(native(bufHandle)->views.get(d));
		}

		 
		void allocateBottomLevelAccelerationStructures(GfxApiHandle h, const BottomLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, BottomLevelAccelerationStructureHandle* blasArrayOut)
		{
			native(h)->getResourceManager()->getAccelerationStructureBuilder()->allocateBottomLevelAccelerationStructures(definitions, nativeArray(blasArrayOut), numberOfDefinitions);
		}
		void buildBottomLevelAccelerationStructures(GfxApiHandle h, CommandBufferHandle buff, const BottomLevelAccelerationStructureBuild* builds, size_t numberOfBuilds)
		{
			native(h)->getResourceManager()->getAccelerationStructureBuilder()->buildBottomLevelAccelerationStructures(native(buff), builds, numberOfBuilds);
		}
		void destroyBottomLevelAccelerationStructures(GfxApiHandle h, BottomLevelAccelerationStructureHandle* structures, size_t numberOfStructures)
		{
			native(h)->getResourceManager()->getAccelerationStructureBuilder()->destroyBottomLevelAccelerationStructures(nativeArray(structures), numberOfStructures);
		}

		TopLevelAccelerationStructureHandle allocateTopLevelAccelerationStructure(GfxApiHandle h, size_t maxInstanceCount)
		{
			return toHandle<TopLevelAccelerationStructureHandle>(native(h)->getResourceManager()->getAccelerationStructureBuilder()->allocateTopLevelAccelerationStructure(maxInstanceCount, native(h)->getGraphicsQueue().queueFamilyIndex));
		}
		void setTopLevelAccelerationStructureInstances(GfxApiHandle h, TopLevelAccelerationStructureHandle tlas, size_t firstInstance, const AccelerationStructureInstanceDefinition* definitions, size_t count)
		{
			native(tlas)->setInstances(firstInstance, definitions, count);
		}
		void buildTopLevelAccelerationStructure(GfxApiHandle h, CommandBufferHandle buff, TopLevelAccelerationStructureHandle tlas, size_t instanceCount)
		{
			native(h)->getResourceManager()->getAccelerationStructureBuilder()->buildTopLevelAccelerationStructure(native(buff), native(tlas), instanceCount);
		}
		void destroyTopLevelAccelerationStructures(GfxApiHandle h, TopLevelAccelerationStructureHandle* structures, size_t numberOfStructures)
		{
			native(h)->getResourceManager()->getAccelerationStructureBuilder()->destroyTopLevelAccelerationStructures(nativeArray(structures), numberOfStructures);
		}


		DescriptorSetLayoutHandle createDescriptorSetLayout(GfxApiHandle h, const DescriptorSetLayoutBinding* bindings, size_t numberOfBindings, DescriptorSetLayoutFlags flags)
		{
			return toHandle<DescriptorSetLayoutHandle>(DescriptorSetLayoutVk::create(native(h), bindings, numberOfBindings, flags));
		}
		void destroyDescriptorSetLayout(GfxApiHandle h, DescriptorSetLayoutHandle layout)
		{
			delete native(layout);
		}

		PipelineLayoutHandle createPipelineLayout(GfxApiHandle h, const PipelineLayoutDescription& desc)
		{
			assert(desc.pushConstantSizeInBytes <= MAX_PUSH_CONSTANT_SIZE_IN_BYTES && (desc.pushConstantSizeInBytes % 4) == 0);

			VkPipelineLayoutCreateInfo info{};
			info.pNext = nullptr;
			info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
			info.flags = 0;

			VkPushConstantRange pushConstantRange{ VK_SHADER_STAGE_ALL, 0, desc.pushConstantSizeInBytes };
			info.pPushConstantRanges = desc.pushConstantSizeInBytes > 0 ? &pushConstantRange : nullptr;
			info.pushConstantRangeCount = desc.pushConstantSizeInBytes > 0 ? 1 : 0;

			Vector<VkDescriptorSetLayout> layouts(desc.numberOfDescSetLayouts);
			for (size_t i = 0; i < desc.numberOfDescSetLayouts; ++i)
			{
				layouts[i] = native(desc.descSetLayouts[i])->getLayout();
			}

			info.setLayoutCount = (uint32_t)desc.numberOfDescSetLayouts;
			info.pSetLayouts = layouts.data();

			VkPipelineLayout layout;
			checkVkResult(vkCreatePipelineLayout(native(h)->getDevice(), &info, VK_ALLOC_CB, &layout));
			return toHandle<PipelineLayoutHandle>(layout);
		}
		void destroyPipelineLayout(GfxApiHandle h, PipelineLayoutHandle layout)
		{
			vkDestroyPipelineLayout(native(h)->getDevice(), native(layout), VK_ALLOC_CB);
		}

		SamplerHandle createSampler(GfxApiHandle h, const SamplerDescription& desc)
		{
			VkSampler handle = VK_NULL_HANDLE;
			VkSamplerCreateInfo info;
			yaptSamplerDescToVk(desc, info);
			VkResult res = vkCreateSampler(native(h)->getDevice(), &info, VK_ALLOC_CB, &handle);
			checkVkResult(res);

			return toHandle<SamplerHandle>(handle);
		}
		void destroySampler(GfxApiHandle h, SamplerHandle sampler)
		{
			native(h)->getResourceManager()->deferredDestroyVkResource(native(sampler));
		}

		ShaderModuleHandle createShaderModuleFromFile(GfxApiHandle h, const char* filepath, ShaderModuleType moduleType, const char* entryPoint, const ShaderModuleDefine* defines, size_t defineCount, const ShaderCompileOptions& options)
		{
			return toHandle<ShaderModuleHandle>(native(h)->getResourceManager()->createShaderModule(filepath, moduleType, entryPoint, defines, defineCount, options));
		}
		void destroyShaderModule(GfxApiHandle h, ShaderModuleHandle m)
		{
			native(h)->getResourceManager()->destroyShaderModule(native(m));
		}

		size_t getQueueId(GfxApiHandle h, QueueType type)
		{
			switch (type)
			{
			case YAPT::QueueType::QUEUE_TYPE_GRAPHICS:
				return native(h)->getGraphicsQueue().queueFamilyIndex;
			case YAPT::QueueType::QUEUE_TYPE_COMPUTE:
				return native(h)->getComputeQueue().queueFamilyIndex;
			default:
				return native(h)->getGraphicsQueue().queueFamilyIndex;
			}
			 
		}

		CommandBufferPoolHandle createCommandBufferPool(GfxApiHandle h, size_t numberOfBuffersPerFrame, size_t queueId, const char* name)
		{
			return toHandle<CommandBufferPoolHandle>(native(h)->getResourceManager()->createCommandBufferPool(numberOfBuffersPerFrame, queueId));
		}
		void destroyCommandBufferPool(GfxApiHandle h, CommandBufferPoolHandle pool)
		{
			native(h)->getResourceManager()->destroyCommandBufferPool(native(pool));
		}

		void resetCommandPool(GfxApiHandle h, CommandBufferPoolHandle pool)
		{
			native(pool)->resetPool(native(h)->getFramePipelineIndex());
		}

		CommandBufferHandle startRecording(GfxApiHandle h, CommandBufferPoolHandle grp, size_t bufferIndex)
		{
			return toHandle<CommandBufferHandle>(native(grp)->beginCommandBufferRecording(native(h)->getFramePipelineIndex(), bufferIndex));
		}
		void stopRecording(GfxApiHandle h, CommandBufferHandle buff)
		{
			CommandBufferPoolVk::endCommandBufferRecording(native(buff));
		}

		void submitCommandBuffers(GfxApiHandle h, CommandBufferHandle* buffers, size_t numberOfBuffers)
		{
			native(h)->submitCommandLists(nativeArray(buffers), numberOfBuffers);
		}

		ComputePipelineStateHandle createComputePipelineState(GfxApiHandle h, const ComputePipelineStateDesc& desc)
		{
			return toHandle<ComputePipelineStateHandle>(ComputePipelineStateVk::create(native(h), desc));
		}
		void destroyComputePipelineState(GfxApiHandle h, ComputePipelineStateHandle state)
		{
			ComputePipelineStateVk::destroy(native(h), native(state));
		}

		GraphicsPipelineStateHandle createGraphicsPipelineState(GfxApiHandle h, const GraphicsPipelineStateDesc& desc)
		{
			return toHandle<GraphicsPipelineStateHandle>(GraphicsPipelineStateVk::create(native(h), desc));
			
		}
		void destroyGraphicsPipelineState(GfxApiHandle h, GraphicsPipelineStateHandle state)
		{
			GraphicsPipelineStateVk::destroy(native(h), native(state));
		}

		RaytracePipelineStateHandle createRaytracePipelineState(GfxApiHandle h, const RaytracePipelineStateDesc& desc)
		{
			return toHandle<RaytracePipelineStateHandle>(RaytracePipelineStateVk::create(native(h), desc));
		}
		void destroyRaytracePipelineState(GfxApiHandle h, RaytracePipelineStateHandle state)
		{
			RaytracePipelineStateVk::destroy(native(h), native(state));
		}

		DescriptorSetPoolHandle createDescriptorSetPool(GfxApiHandle h, DescriptorSetLayoutHandle layout, size_t numberOfDescriptorSets)
		{
			return toHandle<DescriptorSetPoolHandle>(DescriptorSetPoolVk::create(native(h), native(layout), numberOfDescriptorSets));
			
		}
		void destroyDescriptorSetPool(GfxApiHandle h, DescriptorSetPoolHandle pool)
		{
			delete native(pool);
		}


		DescriptorSetHandle getDescriptorSet(GfxApiHandle h, DescriptorSetPoolHandle pool, size_t descSetIndex)
		{
			return toHandle<DescriptorSetHandle>(native(pool)->getDescriptorSet(descSetIndex));
		}

		void useDescriptorSet(GfxApiHandle h, DescriptorSetHandle handle)
		{
			native(handle)->setInUse(true);
		}

		void freeDescriptorSet(GfxApiHandle h, DescriptorSetHandle handle)
		{
			native(handle)->setInUse(false);
		}
		bool isDescriptorSetUnused(GfxApiHandle h, DescriptorSetHandle handle)
		{
			return native(handle)->isInUse();
		}
		 
		 
		void updateDescriptorSet(GfxApiHandle h, DescriptorSetHandle handle, const DescriptorSetUpdate* updates, size_t updateCount)
		{
			native(handle)->updateContents(updates, updateCount);
		}

		void setVertexBuffers(GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle* vertexBuffers, size_t numberOfBuffers, size_t bindingPointOffset)
		{
			const size_t MAX_VERTEX_BUFFERS_TO_BIND = 32;
			VkBuffer buffers[MAX_VERTEX_BUFFERS_TO_BIND];
			VkDeviceSize offsets[MAX_VERTEX_BUFFERS_TO_BIND];

			assert(numberOfBuffers < MAX_VERTEX_BUFFERS_TO_BIND);

			for (size_t i = 0; i < min(numberOfBuffers, MAX_VERTEX_BUFFERS_TO_BIND); ++i)
			{
				buffers[i] = native(vertexBuffers[i])->buffer;
				offsets[i] = native(vertexBuffers[i])->bufferDesc.offsetInBytes;
			}


			vkCmdBindVertexBuffers(native(buff), (uint32_t)bindingPointOffset, (uint32_t)numberOfBuffers, buffers, offsets);

		}
		void setIndexBuffer(GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle indexBuffer)
		{
			vkCmdBindIndexBuffer(native(buff), native(indexBuffer)->buffer, native(indexBuffer)->bufferDesc.offsetInBytes, native(indexBuffer)->bufferDesc.nonStructuredFormat == ResourceFormat::R32_UINT ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
		}

		ShaderTableHandle createShaderTable(GfxApiHandle h, RaytracePipelineStateHandle pso, size_t numberOfRayGenShaders, size_t numberOfMissShaders, size_t numberOfHitGroups)
		{
			return toHandle<ShaderTableHandle>(ShaderTableVk::createShaderTable(native(h), native(pso), numberOfRayGenShaders, numberOfMissShaders, numberOfHitGroups));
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
			native(shaderTable)->writeShaderTableEntries(rayGenBindings, numberOfRayGenBindings, missBindings, numberOfMissBindings,
				hitGroupBindings, numberOfHitGroupBindings);
		}
		RenderGraph* createRenderGraph(GfxApiHandle h)
		{
			return new RenderGraphVk(h);
		}

		void destroyRenderGraph(GfxApiHandle h, RenderGraph* graph)
		{
			delete graph;
		}

		ShaderPipelineReflection* createShaderPipelineReflection(GfxApiHandle h, ShaderModuleHandle* shaderModules, size_t shaderModuleCount)
		{
			return new ShaderPipelineReflectionVk(shaderModules, shaderModuleCount);
		}
		void destroyShaderPipelineReflection(GfxApiHandle h, ShaderPipelineReflection* refl)
		{
			delete refl;
		}


		void setGraphicsPipelineState(GfxApiHandle h, CommandBufferHandle buff, GraphicsPipelineStateHandle pso)
		{
			vkCmdBindPipeline(native(buff), VK_PIPELINE_BIND_POINT_GRAPHICS, native(pso));
		}
		void setComputePipelineState(GfxApiHandle h, CommandBufferHandle buff, ComputePipelineStateHandle pso)
		{
			vkCmdBindPipeline(native(buff), VK_PIPELINE_BIND_POINT_COMPUTE, native(pso));
		}
		void setRaytracePipelineState(GfxApiHandle h, CommandBufferHandle buff, RaytracePipelineStateHandle pso)
		{
			vkCmdBindPipeline(native(buff), VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, native(pso)->getPipeline());
		}

		void bindDescriptorSets(GfxApiHandle h, CommandBufferHandle buff, BindingPoint bindingPoint, PipelineLayoutHandle layout, const DescriptorSetHandle* bindings, size_t firstBindingOffset, size_t numberOfBindings, size_t* dynamicOffsets, size_t numberOfDynamicOffsets)
		{
			const size_t MAX_DESC_SETS_TO_BIND = 32;
			VkDescriptorSet descSets[MAX_DESC_SETS_TO_BIND];
			uint32_t offsets[MAX_DESC_SETS_TO_BIND];

			for (size_t i = 0; i < numberOfBindings; ++i)
			{
				descSets[i] = native(bindings[i])->nativeDescriptorSet();
			}

			for (size_t i = 0; i < numberOfDynamicOffsets; ++i)
			{
				offsets[i] = (uint32_t)dynamicOffsets[i];
			}

			vkCmdBindDescriptorSets(native(buff), yaptBindingPointToVk(bindingPoint), native(layout), (uint32_t)firstBindingOffset, (uint32_t)numberOfBindings, descSets, (uint32_t)numberOfDynamicOffsets, offsets);
		}

		void pushConstants(GfxApiHandle h, CommandBufferHandle buff, BindingPoint bindingPoint, PipelineLayoutHandle layout, uint32_t offsetInBytes, uint32_t sizeInBytes, const void* data)
		{
			assert((offsetInBytes % 4) == 0 && (sizeInBytes % 4) == 0);
			assert(offsetInBytes + sizeInBytes <= MAX_PUSH_CONSTANT_SIZE_IN_BYTES);
			vkCmdPushConstants(native(buff), native(layout), VK_SHADER_STAGE_ALL, offsetInBytes, sizeInBytes, data);
		}

		void setViewports(GfxApiHandle h, CommandBufferHandle buff, const ViewPort* viewports, uint32_t count)
		{
			const uint32_t MAX_VIEWPORTS = 16;
			assert(count <= MAX_VIEWPORTS);
			VkViewport vkViewports[MAX_VIEWPORTS];
			for (uint32_t i = 0; i < count; ++i)
			{
				yaptViewportToVk(viewports[i], vkViewports[i]);
			}
			vkCmdSetViewport(native(buff), 0, count, vkViewports);
		}
		void setScissors(GfxApiHandle h, CommandBufferHandle buff, const ScissorRect* scissors, uint32_t count)
		{
			const uint32_t MAX_SCISSORS = 16;
			assert(count <= MAX_SCISSORS);
			VkRect2D vkScissors[MAX_SCISSORS];
			for (uint32_t i = 0; i < count; ++i)
			{
				yaptScissorsToVk(scissors[i], vkScissors[i]);
			}
			vkCmdSetScissor(native(buff), 0, count, vkScissors);
		}
		void setBlendConstants(GfxApiHandle h, CommandBufferHandle buff, const float* blendConstants)
		{
			vkCmdSetBlendConstants(native(buff), blendConstants);
		}
		void setStencilReference(GfxApiHandle h, CommandBufferHandle buff, uint32_t reference)
		{
			vkCmdSetStencilReference(native(buff), VK_STENCIL_FACE_FRONT_AND_BACK, reference);
		}

		void dispatch(GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z)
		{
			vkCmdDispatch(native(buff), x, y, z);
		}
		static_assert(sizeof(DispatchIndirectArguments) == sizeof(VkDispatchIndirectCommand), "DispatchIndirectArguments must match VkDispatchIndirectCommand");
		void dispatchIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes)
		{
			assert(argumentBuffer != YAPT_NULL_HANDLE);
			assert((argumentOffsetInBytes % 4) == 0);
			vkCmdDispatchIndirect(native(buff), native(argumentBuffer)->buffer, (VkDeviceSize)argumentOffsetInBytes);
		}
		void dispatchRays(GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z, ShaderTableHandle shaderTable)
		{
			VkStridedDeviceAddressRegionKHR raygen = native(shaderTable)->getRayGenShaderTableRange();
			VkStridedDeviceAddressRegionKHR miss = native(shaderTable)->getRayMissShaderTableRange();
			VkStridedDeviceAddressRegionKHR hit = native(shaderTable)->getRayHitShaderTableRange();
			VkStridedDeviceAddressRegionKHR callable = { 0, 0, 0 };

			native(h)->getResourceManager()->getVkExtFuncs().vkCmdTraceRaysKHR(native(buff), &raygen, &miss, &hit, &callable, x, y, z);
		
		}
		void draw(GfxApiHandle h, CommandBufferHandle buff, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
		{
			vkCmdDraw(native(buff), vertexCount, instanceCount, firstVertex, firstInstance);
		}
		void drawIndexed(GfxApiHandle h, CommandBufferHandle buff, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance)
		{
			vkCmdDrawIndexed(native(buff), indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
		}

		static_assert(sizeof(DrawIndirectArguments) == sizeof(VkDrawIndirectCommand), "DrawIndirectArguments must match VkDrawIndirectCommand");
		static_assert(sizeof(DrawIndexedIndirectArguments) == sizeof(VkDrawIndexedIndirectCommand), "DrawIndexedIndirectArguments must match VkDrawIndexedIndirectCommand");

		void drawIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount,
			uint32_t strideInBytes, BufferHandle countBuffer, size_t countOffsetInBytes)
		{
			assert(argumentBuffer != YAPT_NULL_HANDLE);
			assert(strideInBytes >= sizeof(DrawIndirectArguments) && (strideInBytes % 4) == 0);
			assert((argumentOffsetInBytes % 4) == 0 && (countOffsetInBytes % 4) == 0);

			if (countBuffer != YAPT_NULL_HANDLE)
			{
				vkCmdDrawIndirectCount(native(buff), native(argumentBuffer)->buffer, (VkDeviceSize)argumentOffsetInBytes, native(countBuffer)->buffer, (VkDeviceSize)countOffsetInBytes, maxDrawCount, strideInBytes);
			}
			else
			{
				vkCmdDrawIndirect(native(buff), native(argumentBuffer)->buffer, (VkDeviceSize)argumentOffsetInBytes, maxDrawCount, strideInBytes);
			}
		}
		void drawIndexedIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount,
			uint32_t strideInBytes, BufferHandle countBuffer, size_t countOffsetInBytes)
		{
			assert(argumentBuffer != YAPT_NULL_HANDLE);
			assert(strideInBytes >= sizeof(DrawIndexedIndirectArguments) && (strideInBytes % 4) == 0);
			assert((argumentOffsetInBytes % 4) == 0 && (countOffsetInBytes % 4) == 0);

			if (countBuffer != YAPT_NULL_HANDLE)
			{
				vkCmdDrawIndexedIndirectCount(native(buff), native(argumentBuffer)->buffer, (VkDeviceSize)argumentOffsetInBytes, native(countBuffer)->buffer, (VkDeviceSize)countOffsetInBytes, maxDrawCount, strideInBytes);
			}
			else
			{
				vkCmdDrawIndexedIndirect(native(buff), native(argumentBuffer)->buffer, (VkDeviceSize)argumentOffsetInBytes, maxDrawCount, strideInBytes);
			}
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

	YAPT::RendererVk* renderer = new YAPT::RendererVk(config);
	if (!renderer->initialize())
	{
		delete renderer;
		YAPT::unloadDxcModule();
		return nullptr;
	}
	return new YAPT::GfxApiHandle_T{ &YAPT::GfxBackend::s_table, renderer };
}

