#include <Renderer/Shared/Utility/BindlessResourceUtility.h>
#include <assert.h>


namespace YAPT
{
	BindlessResourceUtility::BindlessResourceUtility()
		:m_gfxHandle(YAPT_NULL_HANDLE),
		m_layout(YAPT_NULL_HANDLE),
		m_pool(YAPT_NULL_HANDLE),
		m_descriptorSet(YAPT_NULL_HANDLE)
	{

	}
	BindlessResourceUtility::~BindlessResourceUtility()
	{

	}

	template<typename ViewHandle>
	void BindlessResourceUtility::queueDescriptorUpdate(uint32_t bindingIndex, uint32_t index, ViewHandle handle)
	{
		uint32_t currentIndex = m_numberOfPendingUpdates.fetchAdd(1);
		assert(currentIndex < m_pendingUpdates.size());
		m_handles[currentIndex] = handle;

		DescriptorSetUpdate& update = m_pendingUpdates[currentIndex];
		update.descriptor = DescriptorPtr((ViewHandle*)&m_handles[currentIndex]);
		update.descriptorCount = 1;
		update.dstArrayElement = index;
		update.dstBinding = bindingIndex;
	}


	void BindlessResourceUtility::updateDescriptor(uint32_t index, TextureViewHandle handle)
	{
		queueDescriptorUpdate(m_bindingDef.bindingIndex, index, handle);
	}

	void BindlessResourceUtility::updateDescriptor(uint32_t index, BufferViewHandle handle)
	{
		queueDescriptorUpdate(m_bindingDef.bindingIndex, index, handle);
	}

	void BindlessResourceUtility::init(GfxApiHandle handle, uint32_t numberOfEntries, const DescriptorSetLayoutBinding& bindingDefinition)
	{
		m_gfxHandle = handle;

		m_bindingDef = bindingDefinition;
		m_layout = Gfx::createDescriptorSetLayout(m_gfxHandle, &m_bindingDef, 1, DESCRIPTORSETLAYOUTFLAG_BINDINGS_MAY_ALIAS);
		m_pool = Gfx::createDescriptorSetPool(m_gfxHandle, m_layout, 1);
		m_descriptorSet = Gfx::getDescriptorSet(m_gfxHandle, m_pool, 0);
		m_numberOfPendingUpdates = 0;
		m_pendingUpdates.resize(numberOfEntries);
		m_handles.resize(numberOfEntries);
	}

	void BindlessResourceUtility::flush()
	{
		Gfx::updateDescriptorSet(m_gfxHandle, m_descriptorSet, m_pendingUpdates.data(), m_numberOfPendingUpdates.load());
		m_numberOfPendingUpdates = 0;
	}

	void BindlessResourceUtility::deinit()
	{
		if (m_layout != YAPT_NULL_HANDLE)
		{
			Gfx::destroyDescriptorSetPool(m_gfxHandle, m_pool);
			m_pool = YAPT_NULL_HANDLE;
			m_descriptorSet = YAPT_NULL_HANDLE;

			Gfx::destroyDescriptorSetLayout(m_gfxHandle, m_layout);
			m_layout = YAPT_NULL_HANDLE;
		}
	}
}