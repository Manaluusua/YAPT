#include <Renderer/Shared/Utility/DescriptorSetUtility.h>
#include <deque>
#include <vector>

#include <Gfx/GfxApi.h>
#include <Renderer/Shared/CRenderer.h>

namespace YAPT
{
	struct DescriptorSetUtility::Impl
	{
		std::vector<DescriptorSetPoolHandle> m_descSetPools;
		std::vector<DescriptorSetHandle> m_freeDescriptors;
		std::deque<DescriptorSetHandle> m_pendingDescriptors;
	};

	DescriptorSetUtility::DescriptorSetUtility()
		:m_impl(new Impl),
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
		if (!m_impl) return;
		for (DescriptorSetPoolHandle descSetpool : m_impl->m_descSetPools)
		{
			Gfx::destroyDescriptorSetPool(m_gfx, descSetpool);
		}
		m_impl->m_descSetPools.clear();
	}

	void DescriptorSetUtility::freeDescriptorSet(DescriptorSetHandle handle)
	{
		Gfx::freeDescriptorSet(handle);
		m_impl->m_pendingDescriptors.push_back(handle);
	}
	DescriptorSetHandle DescriptorSetUtility::getNewDescriptorSet()
	{
		DescriptorSetHandle handle = YAPT_NULL_HANDLE;

		if (m_impl->m_freeDescriptors.size() > 0)
		{
			handle = m_impl->m_freeDescriptors.back();
			m_impl->m_freeDescriptors.pop_back();
		}

		if (handle == YAPT_NULL_HANDLE)
		{
			if (m_impl->m_pendingDescriptors.size() > 0)
			{
				while (m_impl->m_pendingDescriptors.size() > 0 && Gfx::isDescriptorSetUnused(m_impl->m_pendingDescriptors.front()))
				{
					m_impl->m_freeDescriptors.push_back(m_impl->m_pendingDescriptors.front());
					m_impl->m_pendingDescriptors.pop_front();
				}

				if (m_impl->m_freeDescriptors.size() > 0)
				{
					handle = m_impl->m_freeDescriptors.back();
					m_impl->m_freeDescriptors.pop_back();
				}
			}
		}
		

		if (handle == YAPT_NULL_HANDLE)
		{
			//if were here, all the descriptors are in use or pending, create new pool
			allocateNewDescSetBatch(m_growAmount);
			assert(m_impl->m_freeDescriptors.size() > 0);
			handle = m_impl->m_freeDescriptors.back();
			m_impl->m_freeDescriptors.pop_back();
		}
		

		Gfx::useDescriptorSet(handle);
		
		return handle;
	}


	void DescriptorSetUtility::allocateNewDescSetBatch(size_t count)
	{
		DescriptorSetPoolHandle pool = Gfx::createDescriptorSetPool(m_gfx, m_descSetLayoutHandle, count);
		m_impl->m_descSetPools.push_back(pool);

		m_impl->m_freeDescriptors.reserve(m_impl->m_freeDescriptors.size() + count);

		for (size_t i = 0; i < count; ++i)
		{
			m_impl->m_freeDescriptors.push_back(Gfx::getDescriptorSet(pool, i));
		}

	}
}