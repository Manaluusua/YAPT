#ifndef YAPT_VK_ACCELERATIONSTRUCTURES_H
#define YAPT_VK_ACCELERATIONSTRUCTURES_H

#include <Gfx/GfxTypes.h>
#include <Gfx/Common/AccelerationStructureMemory.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Gfx/Vk/SimpleBufferAllocationUtility.h>
#include <Common/Vector.h>

namespace YAPT
{
	class ResourceManagerVk;


	class BottomLevelAccelerationStructure
	{
	public:
		BottomLevelAccelerationStructure(ResourceManagerVk& resMngr, const BottomLevelAccelerationStructureDefinition& def);
		//memory is a range of buffer with at least getSizesInfo().accelerationStructureSize bytes
		void create(VkBuffer buffer, const AccelerationStructureRange& memory);
		void destroy();
		void fillBuildInfo(VkAccelerationStructureBuildGeometryInfoKHR* infoOut, const VkAccelerationStructureBuildRangeInfoKHR*& buildRanges);
		const VkAccelerationStructureBuildSizesInfoKHR& getSizesInfo() const { return m_sizesInfo; }
		VkDeviceAddress getAccelerationStructureDeviceAddress() const { return m_address; }
		const AccelerationStructureRange& getMemory() const { return m_memory; }
	private:
		ResourceManagerVk& m_resMngr;
		Vector<VkAccelerationStructureGeometryKHR> m_geometries;
		Vector<VkAccelerationStructureBuildRangeInfoKHR> m_buildRanges;
		VkAccelerationStructureBuildSizesInfoKHR m_sizesInfo;
		AccelerationStructureRange m_memory;
		VkAccelerationStructureKHR m_accStruct;
		VkDeviceAddress m_address;

	};

	class TopLevelAccelerationStructure
	{
	public:
		TopLevelAccelerationStructure(ResourceManagerVk& resMngr, size_t maxInstanceCount, uint32_t queueFamilyIndex);
		void destroy();
		void setInstances(size_t firstInstance, const AccelerationStructureInstanceDefinition* definitions, size_t count);
		//of the next build
		void setInstanceCount(size_t instanceCount);
		void fillBuildInfo(VkAccelerationStructureBuildGeometryInfoKHR* infoOut, const VkAccelerationStructureBuildRangeInfoKHR*& buildRanges);
		const VkAccelerationStructureBuildSizesInfoKHR& getSizesInfo() const { return m_sizesInfo; }
		VkAccelerationStructureKHR GetAccelerationStructure() const { return m_accStruct; }


	private:
		ResourceManagerVk& m_resMngr;
		size_t m_maxInstanceCount;
		VkAccelerationStructureGeometryKHR m_accStructGeometry;
		VkAccelerationStructureBuildRangeInfoKHR m_buildRange;
		VkAccelerationStructureBuildSizesInfoKHR m_sizesInfo;
		SimpleBufferAllocationUtility m_accStructBuffer;
		VkAccelerationStructureKHR m_accStruct;
		BufferHandleVk* m_instances;
	};

}


#endif
