#ifndef YAPT_VK_ACCELERATIONSTRUCTUREBUILDER_H
#define YAPT_VK_ACCELERATIONSTRUCTUREBUILDER_H

#include <Gfx/GfxTypes.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Gfx/Vk/SimpleBufferAllocationUtility.h>

namespace YAPT
{
	class ResourceManagerVk;
	class AccelerationStructureBuilder
	{
	public:

		AccelerationStructureBuilder(ResourceManagerVk& resMngr, VkPhysicalDevice physicalDevice);
		~AccelerationStructureBuilder();

		void allocateBottomLevelAccelerationStructures( const BottomLevelAccelerationStructureDefinition* definitions,  BottomLevelAccelerationStructure** blasArrayOut, size_t numberOfDefinitions);
		void buildBottomLevelAccelerationStructures(VkCommandBuffer cmdList,  BottomLevelAccelerationStructure** blasArray, size_t numberOfStructures);
		void destroyBottomLevelAccelerationStructures(BottomLevelAccelerationStructure** structures, size_t numberOfStructures);

		void allocateTopLevelAccelerationStructures(const TopLevelAccelerationStructureDefinition* definitions, TopLevelAccelerationStructure** tlasArrayOut, size_t numberOfDefinitions);
		void buildTopLevelAccelerationStructures(VkCommandBuffer cmdList, TopLevelAccelerationStructure** tlasArray, size_t numberOfStructures);
		void destroyTopLevelAccelerationStructures(TopLevelAccelerationStructure** structures, size_t numberOfStructures);

	private:

		template<typename AccelerationStructure>
		void build(VkCommandBuffer cmdList, AccelerationStructure** structures, size_t numberOfStructures);

		void freeScratch();
		void allocateScratch(VkDeviceSize sizeInBytes);
		void ensureScratch(VkDeviceSize sizeInBytes);

		ResourceManagerVk& m_resourceMngr;
		SimpleBufferAllocationUtility m_scratchBuffer;
		VkDeviceSize m_scratchAlignment;
		VkDeviceAddress m_scratchAddress;
		VkDeviceSize m_scratchSize;
	};
}


#endif