#pragma once
#include <Gfx/GfxApi.h>
#include <Renderer/CommonDefines.h>
#include <Common/Vector.h>
#include <Common/Atomic.h>
#include <Common/CommonUtilities.h>
namespace YAPT
{
	class BindlessResourceUtility
	{
	public:
		RENDERER_MODULE_INTERFACE BindlessResourceUtility();
		RENDERER_MODULE_INTERFACE ~BindlessResourceUtility();
		YAPT_NOCOPY(BindlessResourceUtility);

		RENDERER_MODULE_INTERFACE void init(GfxApiHandle handle, uint32_t numberOfEntries, const DescriptorSetLayoutBinding& bindingDefinition);
		RENDERER_MODULE_INTERFACE void deinit();

		RENDERER_MODULE_INTERFACE void updateDescriptor(uint32_t index, TextureViewHandle handle);
		RENDERER_MODULE_INTERFACE void updateDescriptor(uint32_t index, BufferViewHandle handle);

		RENDERER_MODULE_INTERFACE void flush();

		DescriptorSetLayoutHandle getLayout() const { return m_layout; }
		const DescriptorSetLayoutBinding& getBindingDefinition() const { return m_bindingDef; }
		DescriptorSetHandle getResourceArrayDescSet() const { return m_descriptorSet; }
	private:

		template<typename ViewHandle>
		void queueDescriptorUpdate(uint32_t bindingIndex, uint32_t index, ViewHandle handle);

		Vector<DescriptorSetUpdate> m_pendingUpdates;
		Vector<void*> m_handles;
		Atomic<uint32_t> m_numberOfPendingUpdates;

		GfxApiHandle m_gfxHandle;
		DescriptorSetLayoutHandle m_layout;
		DescriptorSetPoolHandle m_pool;
		DescriptorSetHandle m_descriptorSet;
		DescriptorSetLayoutBinding m_bindingDef;
	};
}
