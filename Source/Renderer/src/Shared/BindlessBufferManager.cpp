#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/CRenderer.h>

#include <Renderer/Shared/TextureImpl.h>
#include <Common/Logger.h>
namespace YAPT
{
	BindlessBufferManager::BindlessBufferManager(CRenderer* renderer)
		:m_renderer(renderer),
		m_indexAllocator(nullptr)

	{

	}
	BindlessBufferManager::~BindlessBufferManager()
	{
		deinit();
	}

	void BindlessBufferManager::init(uint32_t maxNumberOfBuffers)
	{
		deinit();

		m_indexAllocator = new DeferredFreeArrayIndexAllocator(m_renderer->getPipelineLength() + 1, maxNumberOfBuffers / 32);

		DescriptorSetLayoutBinding b;
		b.accessFlags = ACCESS_FLAGS_READ;
		b.bindingIndex = 0;
		b.descriptorCount = maxNumberOfBuffers;
		b.shaderStages = ALL_SHADER_STAGES;
		b.staticSamplers = nullptr;
		b.type = DescriptorType::STORAGE_BUFFER;
		m_resourceUtility.init(m_renderer->getGfxHandle(), maxNumberOfBuffers, b);
	}

	void BindlessBufferManager::deinit()
	{
		m_resourceUtility.deinit();
		if (m_indexAllocator)
		{
			delete m_indexAllocator;
			m_indexAllocator = nullptr;
		}
	}

	void BindlessBufferManager::flush()
	{
		m_indexAllocator->flush();
		m_resourceUtility.flush();
	}

	void BindlessBufferManager::bufferToBeCreated(BufferDesc& d)
	{
		d.resourceUsage |= RESOURCE_USAGE_STORAGE_BUFFER;
	}

	bool BindlessBufferManager::bufferCreated(BufferImpl* buff)
	{
		uint32_t index = m_indexAllocator->allocate();
		buff->setBindlessResourceArrayIndex(index);
		if (index == ArrayIndexAllocator::INVALID_INDEX)
		{
			YAPT_LOG_ERROR("All bindless buffer descriptors are in use");
			return false;
		}

		BufferViewDesc desc;
		desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		BufferViewHandle handle = Gfx::getBufferView(m_renderer->getGfxHandle(), buff->getResourceHandle(), desc);

		m_resourceUtility.updateDescriptor(index, handle);
		return true;
	}	
	
	
	void BindlessBufferManager::bufferReleased(BufferImpl* buff)
	{
		uint32_t index = buff->getBindlessResourceArrayIndex();
		if (index != ArrayIndexAllocator::INVALID_INDEX)
		{
			m_indexAllocator->free(index);
		}
		buff->setBindlessResourceArrayIndex(uint32_t(-1));
	}

}