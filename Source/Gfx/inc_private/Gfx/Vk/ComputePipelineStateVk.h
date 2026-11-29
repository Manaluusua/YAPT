#pragma once


#include <Gfx/Vk/CommonVk.h>
#include <Gfx/GfxTypes.h>
#include <Gfx/Vk/PlatformtypesVk.h>
namespace YAPT
{

	class ComputePipelineStateVk
	{
	public:
		static VkPipeline create(RendererVk* renderer, const ComputePipelineStateDesc& desc);
		static void destroy(RendererVk* renderer, VkPipeline pipeline);
	};
}