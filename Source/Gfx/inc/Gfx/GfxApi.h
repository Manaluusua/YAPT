#ifndef YAPT_SHARED_GFXAPI_H
#define YAPT_SHARED_GFXAPI_H

#include "GfxTypes.h"
#include <Gfx/CommonDefines.h>

namespace YAPT
{

	namespace Gfx
	{

		
		//Common API calls
		GFX_MODULE_INTERFACE GfxApiHandle createGfxApiHandle(const GfxApiInitConfig& config);
		GFX_MODULE_INTERFACE void destroyGfxApiHandle(GfxApiHandle h);

		GFX_MODULE_INTERFACE void prepare(GfxApiHandle h);
		GFX_MODULE_INTERFACE void renderBegin(GfxApiHandle h);
		GFX_MODULE_INTERFACE void executeBegin(GfxApiHandle h);
		GFX_MODULE_INTERFACE void executeEnd(GfxApiHandle h);

		GFX_MODULE_INTERFACE void waitForDeviceIdle(GfxApiHandle h);

		GFX_MODULE_INTERFACE GfxApiConventions getApiConventions(GfxApiHandle h);

		//swapchain
		GFX_MODULE_INTERFACE SwapChainHandle createSwapChain(GfxApiHandle h, const WindowSurfaceDefinition& windowSurface);
		GFX_MODULE_INTERFACE void destroySwapChain(GfxApiHandle h, SwapChainHandle swapChain);
		GFX_MODULE_INTERFACE TextureHandle getTextureHandleToNextBackbuffer(SwapChainHandle swapChain);
		GFX_MODULE_INTERFACE void present(GfxApiHandle h, SwapChainHandle swapChain);

		GFX_MODULE_INTERFACE TextureHandle createTexture(GfxApiHandle h, const TextureDesc& desc, const ResourceStateDescription& initialState, const char* name);
		GFX_MODULE_INTERFACE BufferHandle createBuffer(GfxApiHandle h, const BufferDesc& desc, const ResourceStateDescription& initialState, const char* name);
		GFX_MODULE_INTERFACE const TextureDesc& getDesc(GfxApiHandle h, TextureHandle handle);
		GFX_MODULE_INTERFACE const BufferDesc& getDesc(GfxApiHandle h, BufferHandle handle);
		GFX_MODULE_INTERFACE void destroyTexture(GfxApiHandle h, TextureHandle handle);
		GFX_MODULE_INTERFACE void destroyBuffer(GfxApiHandle h, BufferHandle handle);

		GFX_MODULE_INTERFACE size_t getBufferMinimumAlignment(GfxApiHandle h, ResourceUsage resourceUsage);

		GFX_MODULE_INTERFACE void uploadBuffer(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType);
		//data is assumed to be: arraySlice * mipCount ie. all mip levels of first array slice, then all mips of second array slice etc.
		GFX_MODULE_INTERFACE void uploadTexture(GfxApiHandle h, TextureHandle image, uint32_t arraySliceOffset, uint32_t arraySliceCount, uint32_t mipOffset, uint32_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage = ResourceStateDescription::defaultAfterCopyTextureState());
		GFX_MODULE_INTERFACE void* map(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes);
		GFX_MODULE_INTERFACE void unmap(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes);
		GFX_MODULE_INTERFACE void* map(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset);
		GFX_MODULE_INTERFACE void unmap(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset);
		//layout of the memory map() returns for the given subresource, all zeroes if the texture can not be mapped
		GFX_MODULE_INTERFACE TextureSubresourceLayout getMappedSubresourceLayout(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset);

		GFX_MODULE_INTERFACE void* mapFromUploadStage(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType);
		GFX_MODULE_INTERFACE void unmapFromUploadStage(GfxApiHandle h, BufferHandle handle);

		GFX_MODULE_INTERFACE TextureViewHandle getTextureView(GfxApiHandle h, TextureHandle texHandle, const TextureViewDesc& desc);
		GFX_MODULE_INTERFACE BufferViewHandle getBufferView(GfxApiHandle h, BufferHandle bufHandle, const BufferViewDesc& desc);
		
		GFX_MODULE_INTERFACE void allocateBottomLevelAccelerationStructures(GfxApiHandle h, const BottomLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, BottomLevelAccelerationStructureHandle* blasArrayOut);
		GFX_MODULE_INTERFACE void buildBottomLevelAccelerationStructures(GfxApiHandle h, CommandBufferHandle buff, BottomLevelAccelerationStructureHandle* blasArray, size_t numberOfStructures);
		GFX_MODULE_INTERFACE void destroyBottomLevelAccelerationStructures(GfxApiHandle h, BottomLevelAccelerationStructureHandle* structures, size_t numberOfStructures);

		GFX_MODULE_INTERFACE void allocateTopLevelAccelerationStructures(GfxApiHandle h, const TopLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, TopLevelAccelerationStructureHandle* tlasArray);
		GFX_MODULE_INTERFACE void buildTopLevelAccelerationStructures(GfxApiHandle h, CommandBufferHandle buff, TopLevelAccelerationStructureHandle* tlasArray, size_t numberOfStructures);
		GFX_MODULE_INTERFACE void destroyTopLevelAccelerationStructures(GfxApiHandle h, TopLevelAccelerationStructureHandle* structures, size_t numberOfStructures);

		GFX_MODULE_INTERFACE SamplerHandle createSampler(GfxApiHandle h, const SamplerDescription& desc);
		GFX_MODULE_INTERFACE void destroySampler(GfxApiHandle h, SamplerHandle sampler);

		GFX_MODULE_INTERFACE ShaderModuleHandle createShaderModuleFromFile(GfxApiHandle h, const char* filepath, ShaderModuleType moduleType, const char* entryPoint, const ShaderModuleDefine* defines, size_t defineCount, const ShaderCompileOptions& options);
		GFX_MODULE_INTERFACE void destroyShaderModule(GfxApiHandle h, ShaderModuleHandle m);

		GFX_MODULE_INTERFACE DescriptorSetLayoutHandle createDescriptorSetLayout(GfxApiHandle h, const DescriptorSetLayoutBinding* bindings, size_t numberOfBindings, DescriptorSetLayoutFlags flags);
		GFX_MODULE_INTERFACE void destroyDescriptorSetLayout(GfxApiHandle h, DescriptorSetLayoutHandle layout);

		GFX_MODULE_INTERFACE PipelineLayoutHandle createPipelineLayout(GfxApiHandle h, const DescriptorSetLayoutHandle* descSetLayouts, size_t numberOfDescriptorSetLayouts);
		GFX_MODULE_INTERFACE void destroyPipelineLayout(GfxApiHandle h, PipelineLayoutHandle layout);

		//commandlists
		GFX_MODULE_INTERFACE size_t getQueueId(GfxApiHandle h, QueueType type);

		GFX_MODULE_INTERFACE CommandBufferPoolHandle createCommandBufferPool(GfxApiHandle h, size_t numberOfBuffersPerFrame, size_t queueId, const char* name);
		GFX_MODULE_INTERFACE void destroyCommandBufferPool(GfxApiHandle h, CommandBufferPoolHandle group);

		GFX_MODULE_INTERFACE void resetCommandPool(GfxApiHandle h, CommandBufferPoolHandle pool);
		GFX_MODULE_INTERFACE CommandBufferHandle startRecording(GfxApiHandle h, CommandBufferPoolHandle pool, size_t bufferIndex);
		GFX_MODULE_INTERFACE void stopRecording(GfxApiHandle h, CommandBufferHandle buff);

		GFX_MODULE_INTERFACE void submitCommandBuffers(GfxApiHandle h, CommandBufferHandle* buffers, size_t numberOfBuffers);

		//psoS
		GFX_MODULE_INTERFACE ComputePipelineStateHandle createComputePipelineState(GfxApiHandle h, const ComputePipelineStateDesc& desc);
		GFX_MODULE_INTERFACE void destroyComputePipelineState(GfxApiHandle h, ComputePipelineStateHandle state);

		GFX_MODULE_INTERFACE GraphicsPipelineStateHandle createGraphicsPipelineState(GfxApiHandle h, const GraphicsPipelineStateDesc& desc);
		GFX_MODULE_INTERFACE void destroyGraphicsPipelineState(GfxApiHandle h, GraphicsPipelineStateHandle state);

		GFX_MODULE_INTERFACE RaytracePipelineStateHandle createRaytracePipelineState(GfxApiHandle h, const RaytracePipelineStateDesc& desc);
		GFX_MODULE_INTERFACE void destroyRaytracePipelineState(GfxApiHandle h, RaytracePipelineStateHandle state);

		GFX_MODULE_INTERFACE DescriptorSetPoolHandle createDescriptorSetPool(GfxApiHandle h, DescriptorSetLayoutHandle layout, size_t numberOfDescriptorSets);
		GFX_MODULE_INTERFACE void destroyDescriptorSetPool(GfxApiHandle h, DescriptorSetPoolHandle pool);

		GFX_MODULE_INTERFACE DescriptorSetHandle getDescriptorSet(DescriptorSetPoolHandle pool, size_t descSetIndex);
		GFX_MODULE_INTERFACE void useDescriptorSet(DescriptorSetHandle handle);
		GFX_MODULE_INTERFACE void freeDescriptorSet(DescriptorSetHandle handle);
		GFX_MODULE_INTERFACE bool isDescriptorSetUnused(DescriptorSetHandle handle);
		
		GFX_MODULE_INTERFACE void updateDescriptorSet(GfxApiHandle h, DescriptorSetHandle handle, const DescriptorSetUpdate* updates, size_t updateCount);

		GFX_MODULE_INTERFACE void setVertexBuffers(GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle* vertexBuffers, size_t numberOfBuffers, size_t bindingPointOffset);
		GFX_MODULE_INTERFACE void setIndexBuffer(GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle indexBuffer);

		GFX_MODULE_INTERFACE ShaderTableHandle createShaderTable(GfxApiHandle h, RaytracePipelineStateHandle pso, size_t numberOfRayGenShaders, size_t numberOfMissShaders, size_t numberOfHitGroups);
		GFX_MODULE_INTERFACE void destroyShaderTable(GfxApiHandle h, ShaderTableHandle shaderTable);
		GFX_MODULE_INTERFACE void setShaderTableEntries(GfxApiHandle h, ShaderTableHandle shaderTable,
			const ShaderTableEntry* rayGenBindings, size_t numberOfRayGenBindings,
			const ShaderTableEntry* missBindings, size_t numberOfMissBindings,
			const ShaderTableEntry* hitGroupBindings, size_t numberOfHitGroupBindings);

		GFX_MODULE_INTERFACE RenderGraph* createRenderGraph(GfxApiHandle h);
		GFX_MODULE_INTERFACE void destroyRenderGraph(GfxApiHandle h, RenderGraph* graph);
		
		GFX_MODULE_INTERFACE ShaderPipelineReflection* createShaderPipelineReflection(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);
		GFX_MODULE_INTERFACE void destroyShaderPipelineReflection(ShaderPipelineReflection* refl);

		GFX_MODULE_INTERFACE FenceHandle acquireFence(GfxApiHandle h, FenceType type);
		GFX_MODULE_INTERFACE FenceState getFenceState(GfxApiHandle h, FenceHandle handle);
		GFX_MODULE_INTERFACE void freeFence(GfxApiHandle h, FenceHandle handle);

		GFX_MODULE_INTERFACE void readback(GfxApiHandle h, ReadbackDefinitions& def, GpuDownloadStage stage, FenceHandle fenceToSignal);


		GFX_MODULE_INTERFACE void setGraphicsPipelineState(GfxApiHandle h, CommandBufferHandle buff, GraphicsPipelineStateHandle pso);
		GFX_MODULE_INTERFACE void setComputePipelineState(GfxApiHandle h, CommandBufferHandle buff, ComputePipelineStateHandle pso);
		GFX_MODULE_INTERFACE void setRaytracePipelineState(GfxApiHandle h, CommandBufferHandle buff, RaytracePipelineStateHandle pso);

		GFX_MODULE_INTERFACE void bindDescriptorSets(GfxApiHandle h, CommandBufferHandle buff, BindingPoint bindingPoint, PipelineLayoutHandle layout, const DescriptorSetHandle* bindings, size_t firstBindingOffset, size_t numberOfBindings, size_t* dynamicOffsets, size_t numberOfDynamicOffsets);

		GFX_MODULE_INTERFACE void dispatch(GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z);
		GFX_MODULE_INTERFACE void dispatchRays(GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z, ShaderTableHandle shaderTable);
		GFX_MODULE_INTERFACE void draw(GfxApiHandle h, CommandBufferHandle buff, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance);
		GFX_MODULE_INTERFACE void drawIndexed(GfxApiHandle h, CommandBufferHandle buff, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance);
		//issues maxDrawCount draws, or min(countBuffer value, maxDrawCount) if countBuffer is given
		GFX_MODULE_INTERFACE void drawIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount,
			uint32_t strideInBytes = sizeof(DrawIndirectArguments), BufferHandle countBuffer = YAPT_NULL_HANDLE, size_t countOffsetInBytes = 0);
		GFX_MODULE_INTERFACE void drawIndexedIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount,
			uint32_t strideInBytes = sizeof(DrawIndexedIndirectArguments), BufferHandle countBuffer = YAPT_NULL_HANDLE, size_t countOffsetInBytes = 0);

	}
	
}

#endif