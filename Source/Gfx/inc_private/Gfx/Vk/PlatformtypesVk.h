#pragma once

#include <Gfx/Vk/CommonVk.h>
#include <vk_mem_alloc.h>
#include <Gfx/GfxTypes.h>
#include <Gfx/Common/HandleCast.h>

#if !defined(VK_USE_64_BIT_PTR_DEFINES) || VK_USE_64_BIT_PTR_DEFINES != 1
#error "Vulkan handles are carried in pointer sized Gfx handles, 64 bit pointer handle defines are required"
#endif

#include <vector>
#include <string>

namespace YAPT
{
	class RendererVk;
	class ComputePipelineStateVk;
	class CommandBufferPoolVk;
	class DescriptorSetLayoutVk;
	class DescriptorSetPoolVk;
	class DescriptorSetVk;
	class SwapChainVk;
	class RaytracePipelineStateVk;
	class ResourceAllocationPoolVk;
	class ShaderTableVk;
	struct ShaderModuleVk;
	struct TextureHandleVk;
	struct BufferHandleVk;
	struct BufferViewVk;
	struct RenderPassHandleVk;
	class BottomLevelAccelerationStructure;
	class TopLevelAccelerationStructure;
	typedef VmaAllocation Allocation;

	typedef ResourceAllocationPoolVk* ResourceAllocationPoolHandle;

	YAPT_GFX_NATIVE_HANDLE(BottomLevelAccelerationStructureHandle, BottomLevelAccelerationStructure*)
	YAPT_GFX_NATIVE_HANDLE(TopLevelAccelerationStructureHandle, TopLevelAccelerationStructure*)
	template<> struct NativeHandle<GfxApiHandle> { typedef RendererVk* Type; };
	template<> inline RendererVk* native<GfxApiHandle>(GfxApiHandle h) { return static_cast<RendererVk*>(h->backend); }
	YAPT_GFX_NATIVE_HANDLE(TextureHandle, TextureHandleVk*)
	YAPT_GFX_NATIVE_HANDLE(BufferHandle, BufferHandleVk*)
	YAPT_GFX_NATIVE_HANDLE(TextureViewHandle, VkImageView)
	YAPT_GFX_NATIVE_HANDLE(BufferViewHandle, BufferViewVk*)
	YAPT_GFX_NATIVE_HANDLE(SwapChainHandle, SwapChainVk*)
	YAPT_GFX_NATIVE_HANDLE(CommandBufferPoolHandle, CommandBufferPoolVk*)
	YAPT_GFX_NATIVE_HANDLE(CommandBufferHandle, VkCommandBuffer)
	YAPT_GFX_NATIVE_HANDLE(GraphicsPipelineStateHandle, VkPipeline)
	YAPT_GFX_NATIVE_HANDLE(ComputePipelineStateHandle, VkPipeline)
	YAPT_GFX_NATIVE_HANDLE(RaytracePipelineStateHandle, RaytracePipelineStateVk*)
	YAPT_GFX_NATIVE_HANDLE(RenderPassHandle, const RenderPassHandleVk*)
	YAPT_GFX_NATIVE_HANDLE(DescriptorSetLayoutHandle, DescriptorSetLayoutVk*)
	YAPT_GFX_NATIVE_HANDLE(PipelineLayoutHandle, VkPipelineLayout)
	YAPT_GFX_NATIVE_HANDLE(ShaderModuleHandle, ShaderModuleVk*)
	YAPT_GFX_NATIVE_HANDLE(SamplerHandle, VkSampler)
	YAPT_GFX_NATIVE_HANDLE(DescriptorSetPoolHandle, DescriptorSetPoolVk*)
	YAPT_GFX_NATIVE_HANDLE(DescriptorSetHandle, DescriptorSetVk*)
	YAPT_GFX_NATIVE_HANDLE(ShaderTableHandle, ShaderTableVk*)

	struct QueueDefinitionVk
	{
		VkQueue queue;
		uint32_t queueFamilyIndex;
		uint32_t queueIndex;
		VkQueueFamilyProperties props;
	};

	struct RenderPassHandleVk
	{
		VkRenderPass pass;
		uint32_t index;
	};

	enum CommandQueueType
	{
		COMMANDQUEUETYPE_GRAPHICS = 0,
		COMMANDQUEUETYPE_COMPUTE,
		COMMANDQUEUETYPE_COPY,
		COMMANDQUEUETYPE_COUNT
	};

}
