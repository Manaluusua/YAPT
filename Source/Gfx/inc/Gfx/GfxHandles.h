#ifndef YAPT_SHARED_GFXHANDLES_H
#define YAPT_SHARED_GFXHANDLES_H

#include <cstdint>

#define YAPT_NULL_HANDLE nullptr

#define YAPT_GFX_DECLARE_HANDLE(Name) struct Name##_T; typedef Name##_T* Name;

namespace YAPT
{
	struct GfxApiTable;
	//created by a backend's yaptCreateGfxApi, every Gfx:: call dispatches through api
	struct GfxApiHandle_T
	{
		const GfxApiTable* api;
		void* backend;
	};
	typedef GfxApiHandle_T* GfxApiHandle;
	YAPT_GFX_DECLARE_HANDLE(TextureHandle)
	YAPT_GFX_DECLARE_HANDLE(BufferHandle)
	YAPT_GFX_DECLARE_HANDLE(TextureViewHandle)
	YAPT_GFX_DECLARE_HANDLE(BufferViewHandle)
	YAPT_GFX_DECLARE_HANDLE(SwapChainHandle)
	YAPT_GFX_DECLARE_HANDLE(CommandBufferPoolHandle)
	YAPT_GFX_DECLARE_HANDLE(CommandBufferHandle)
	YAPT_GFX_DECLARE_HANDLE(GraphicsPipelineStateHandle)
	YAPT_GFX_DECLARE_HANDLE(ComputePipelineStateHandle)
	YAPT_GFX_DECLARE_HANDLE(RaytracePipelineStateHandle)
	YAPT_GFX_DECLARE_HANDLE(RenderPassHandle)
	YAPT_GFX_DECLARE_HANDLE(DescriptorSetLayoutHandle)
	YAPT_GFX_DECLARE_HANDLE(PipelineLayoutHandle)
	YAPT_GFX_DECLARE_HANDLE(ShaderModuleHandle)
	YAPT_GFX_DECLARE_HANDLE(SamplerHandle)
	YAPT_GFX_DECLARE_HANDLE(DescriptorSetPoolHandle)
	YAPT_GFX_DECLARE_HANDLE(DescriptorSetHandle)
	YAPT_GFX_DECLARE_HANDLE(ShaderTableHandle)
	YAPT_GFX_DECLARE_HANDLE(BottomLevelAccelerationStructureHandle)
	YAPT_GFX_DECLARE_HANDLE(TopLevelAccelerationStructureHandle)

	typedef uint32_t FenceHandle;
	constexpr uint32_t InvalidFenceHandle = uint32_t(-1);
}

#endif
