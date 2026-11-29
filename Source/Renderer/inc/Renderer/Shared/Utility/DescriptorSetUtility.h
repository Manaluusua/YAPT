#pragma once

#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Common/ImplPtr.h>

namespace YAPT
{
	class Renderer;
	class DescriptorSetUtility
	{
	public:

		RENDERER_MODULE_INTERFACE DescriptorSetUtility();
		RENDERER_MODULE_INTERFACE ~DescriptorSetUtility();
		RENDERER_MODULE_INTERFACE DescriptorSetUtility(DescriptorSetUtility&&) noexcept;
		RENDERER_MODULE_INTERFACE DescriptorSetUtility& operator=(DescriptorSetUtility&&) noexcept;

		RENDERER_MODULE_INTERFACE void init(GfxApiHandle gfx, DescriptorSetLayoutHandle layoutHandle);
		RENDERER_MODULE_INTERFACE void deinit();
		RENDERER_MODULE_INTERFACE void freeDescriptorSet(DescriptorSetHandle handle);
		RENDERER_MODULE_INTERFACE DescriptorSetHandle getNewDescriptorSet();

		RENDERER_MODULE_INTERFACE void preAllocate(size_t num);

		void setGrowAmount(size_t v) { m_growAmount = v; }
	private:

		RENDERER_MODULE_INTERFACE void allocateNewDescSetBatch(size_t count);

		struct Impl;
		ImplPtr<Impl> m_impl;

		DescriptorSetLayoutHandle m_descSetLayoutHandle;
		GfxApiHandle m_gfx;
		size_t m_growAmount;
	};


}
