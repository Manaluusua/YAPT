#pragma once


#include <Gfx/Vk/CommonVk.h>
#include <Gfx/GfxTypes.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Gfx/Vk/RendererVk.h>
#include <Common/Vector.h>
namespace YAPT
{
	class DescriptorSetLayoutVk;
	class DescriptorSetVk
	{
	public:

		DescriptorSetVk(RendererVk* r, VkDescriptorSet set, DescriptorSetLayoutVk* layout);
		~DescriptorSetVk();

		void setInUse(bool inUse)
		{
			m_inUse = inUse;
			if (!inUse)
			{
				m_frameLastUsed = m_renderer->getFrameNumber();
			}
		}

		bool isInUse()
		{
			if (m_inUse) return false;
			return (m_frameLastUsed + m_renderer->getFramePipelineLength()) < m_renderer->getFrameNumber();
		}

		void updateContents(const DescriptorSetUpdate* updates, size_t updateCount);

		VkDescriptorSet nativeDescriptorSet() { return m_set; }

	private:
		RendererVk* m_renderer;
		VkDescriptorSet m_set;
		DescriptorSetLayoutVk* m_layout;

		Vector<VkWriteDescriptorSet> m_descSetWritesCache;
		Vector<VkWriteDescriptorSetAccelerationStructureKHR> m_accStructWriteCache;
		Vector<VkDescriptorBufferInfo> m_descriptorBufferInfoScratch;
		Vector<VkDescriptorImageInfo> m_descriptoImageInfoScratch;
		Vector<VkBufferView> m_descriptorTexelBufferScratch;
		Vector<VkAccelerationStructureKHR> m_accelerationStructureRefScratch;

		size_t m_frameLastUsed;
		bool m_inUse;
	};

}
