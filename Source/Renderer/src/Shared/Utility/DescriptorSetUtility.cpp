#include <Renderer/Shared/Utility/DescriptorSetUtility.h>
#include <vector>

#include <Gfx/GfxApi.h>
#include <Renderer/Shared/CRenderer.h>

namespace YAPT
{
	DescriptorSetUtility::DescriptorSetUtility()
		:m_pendingDescriptorsHead(0),
		m_gfx(YAPT_NULL_HANDLE),
		m_descSetLayoutHandle(YAPT_NULL_HANDLE),
		m_growAmount(8)
	{

	}
	DescriptorSetUtility::~DescriptorSetUtility()
	{
		deinit();
	}

	DescriptorSetUtility::DescriptorSetUtility(DescriptorSetUtility&&) noexcept = default;
	DescriptorSetUtility& DescriptorSetUtility::operator=(DescriptorSetUtility&&) noexcept = default;

	void DescriptorSetUtility::init(GfxApiHandle gfx, DescriptorSetLayoutHandle layoutHandle)
	{
		m_gfx = gfx;
		m_descSetLayoutHandle = layoutHandle;

	}

	void DescriptorSetUtility::preAllocate(size_t num)
	{
		allocateNewDescSetBatch(num);
	}


	void DescriptorSetUtility::deinit()
	{
		for (DescriptorSetPoolHandle descSetpool : m_descSetPools)
		{
			Gfx::destroyDescriptorSetPool(m_gfx, descSetpool);
		}
		m_descSetPools.clear();
	}

	void DescriptorSetUtility::freeDescriptorSet(DescriptorSetHandle handle)
	{
		Gfx::freeDescriptorSet(m_gfx, handle);
		m_pendingDescriptors.push_back(handle);
	}
	DescriptorSetHandle DescriptorSetUtility::getNewDescriptorSet()
	{
		DescriptorSetHandle handle = YAPT_NULL_HANDLE;

		if (m_freeDescriptors.size() > 0)
		{
			handle = m_freeDescriptors.back();
			m_freeDescriptors.pop_back();
		}

		if (handle == YAPT_NULL_HANDLE)
		{
			if (m_pendingDescriptorsHead < m_pendingDescriptors.size())
			{
				while (m_pendingDescriptorsHead < m_pendingDescriptors.size() && Gfx::isDescriptorSetUnused(m_gfx, m_pendingDescriptors[m_pendingDescriptorsHead]))
				{
					m_freeDescriptors.push_back(m_pendingDescriptors[m_pendingDescriptorsHead]);
					++m_pendingDescriptorsHead;
				}
				compactPendingDescriptors();

				if (m_freeDescriptors.size() > 0)
				{
					handle = m_freeDescriptors.back();
					m_freeDescriptors.pop_back();
				}
			}
		}
		

		if (handle == YAPT_NULL_HANDLE)
		{
			//if were here, all the descriptors are in use or pending, create new pool
			allocateNewDescSetBatch(m_growAmount);
			assert(m_freeDescriptors.size() > 0);
			handle = m_freeDescriptors.back();
			m_freeDescriptors.pop_back();
		}
		

		Gfx::useDescriptorSet(m_gfx, handle);
		
		return handle;
	}


	void DescriptorSetUtility::compactPendingDescriptors()
	{
		size_t remaining = m_pendingDescriptors.size() - m_pendingDescriptorsHead;
		for (size_t i = 0; i < remaining; ++i)
		{
			m_pendingDescriptors[i] = m_pendingDescriptors[m_pendingDescriptorsHead + i];
		}
		m_pendingDescriptors.resize(remaining);
		m_pendingDescriptorsHead = 0;
	}

	void DescriptorSetUtility::allocateNewDescSetBatch(size_t count)
	{
		DescriptorSetPoolHandle pool = Gfx::createDescriptorSetPool(m_gfx, m_descSetLayoutHandle, count);
		m_descSetPools.push_back(pool);

		m_freeDescriptors.reserve(m_freeDescriptors.size() + count);

		for (size_t i = 0; i < count; ++i)
		{
			m_freeDescriptors.push_back(Gfx::getDescriptorSet(m_gfx, pool, i));
		}

	}
}