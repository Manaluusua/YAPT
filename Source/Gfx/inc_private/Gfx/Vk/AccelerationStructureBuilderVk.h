#ifndef YAPT_VK_ACCELERATIONSTRUCTUREBUILDER_H
#define YAPT_VK_ACCELERATIONSTRUCTUREBUILDER_H

#include <Gfx/GfxTypes.h>
#include <Gfx/Common/AccelerationStructureMemory.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Gfx/Vk/SimpleBufferAllocationUtility.h>

namespace YAPT
{
	class ResourceManagerVk;
	class AccelerationStructureBuilder
	{
	public:

		AccelerationStructureBuilder(ResourceManagerVk& resMngr, VkPhysicalDevice physicalDevice, size_t pipelineLength);
		~AccelerationStructureBuilder();

		//after the wait for the oldest frame in flight
		void startFrame();

		void allocateBottomLevelAccelerationStructures( const BottomLevelAccelerationStructureDefinition* definitions,  BottomLevelAccelerationStructure** blasArrayOut, size_t numberOfDefinitions);
		void buildBottomLevelAccelerationStructures(VkCommandBuffer cmdList,  BottomLevelAccelerationStructure** blasArray, size_t numberOfStructures);
		void destroyBottomLevelAccelerationStructures(BottomLevelAccelerationStructure** structures, size_t numberOfStructures);

		TopLevelAccelerationStructure* allocateTopLevelAccelerationStructure(size_t maxInstanceCount, uint32_t queueFamilyIndex);
		void buildTopLevelAccelerationStructure(VkCommandBuffer cmdList, TopLevelAccelerationStructure* tlas, size_t instanceCount);
		void destroyTopLevelAccelerationStructures(TopLevelAccelerationStructure** structures, size_t numberOfStructures);

	private:

		template<typename AccelerationStructure>
		void build(VkCommandBuffer cmdList, AccelerationStructure** structures, size_t numberOfStructures);

		void freeScratch();

		ResourceManagerVk& m_resourceMngr;
		AccelerationStructureMemory<SimpleBufferAllocationUtility> m_bottomLevelMemory;
		SimpleBufferAllocationUtility m_scratchBuffer;
		VkDeviceSize m_scratchAlignment;
		VkDeviceAddress m_scratchAddress;
		AccelerationStructureScratchSize m_scratchSize;
	};
}


#endif
