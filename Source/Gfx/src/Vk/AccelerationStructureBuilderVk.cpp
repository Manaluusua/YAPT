#include <Gfx/Vk/AccelerationStructureBuilderVk.h>
#include <Common/CommonUtilities.h>
#include <algorithm>
#include <vector>
#include <Gfx/Vk/AccelerationStructuresVk.h>
#include <Gfx/Vk/ResourceManagerVk.h>

namespace YAPT
{
	const uint32_t DEFAULT_SCRATCH_SIZE = 1024 * 1024 * 64;
	//ray queries are only used in compute shaders
	const VkPipelineStageFlags ACCELERATION_STRUCTURE_TRACE_STAGES = VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;

	AccelerationStructureBuilder::AccelerationStructureBuilder(ResourceManagerVk& resMngr, VkPhysicalDevice physicalDevice)
		:m_resourceMngr(resMngr),
		m_scratchAddress(0),
		m_scratchSize(0)
	{
		VkPhysicalDeviceAccelerationStructurePropertiesKHR accelerationStructureProperties = {};
		accelerationStructureProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
		VkPhysicalDeviceProperties2 properties = {};
		properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		properties.pNext = &accelerationStructureProperties;
		vkGetPhysicalDeviceProperties2(physicalDevice, &properties);
		m_scratchAlignment = accelerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;

		allocateScratch(DEFAULT_SCRATCH_SIZE);
	}

	AccelerationStructureBuilder::~AccelerationStructureBuilder()
	{
		freeScratch();
	}

	void AccelerationStructureBuilder::allocateBottomLevelAccelerationStructures(const BottomLevelAccelerationStructureDefinition* definitions, BottomLevelAccelerationStructure** blasArrayOut, size_t numberOfDefinitions)
	{

		for (size_t blasInd = 0; blasInd < numberOfDefinitions; ++blasInd)
		{
			const BottomLevelAccelerationStructureDefinition& def = definitions[blasInd];
			BottomLevelAccelerationStructure* blas = new BottomLevelAccelerationStructure(m_resourceMngr, def);
			blas->allocate(VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
			blasArrayOut[blasInd] = blas;
		}


	}
	template<typename AccelerationStructure>
	void AccelerationStructureBuilder::build(VkCommandBuffer cmdList, AccelerationStructure** structures, size_t numberOfStructures)
	{
		if (numberOfStructures == 0) return;

		std::vector<VkAccelerationStructureBuildGeometryInfoKHR> buildInfo(numberOfStructures);
		std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> buildRanges(numberOfStructures);

		auto flush = [&](size_t entryOffset, size_t count, VkPipelineStageFlags dstStages)
		{
			m_resourceMngr.getVkExtFuncs().vkCmdBuildAccelerationStructuresKHR(cmdList, (uint32_t)count, buildInfo.data() + entryOffset, buildRanges.data() + entryOffset);

			//the next build reads the structures and writes to the same scratch memory
			VkMemoryBarrier barrier = {};
			barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
			barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
			barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
			vkCmdPipelineBarrier(cmdList, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, dstStages, 0, 1, &barrier, 0, nullptr, 0, nullptr);
		};

		VkDeviceSize largestScratchSize = 0;
		for (size_t i = 0; i < numberOfStructures; ++i)
		{
			largestScratchSize = std::max(largestScratchSize, align(structures[i]->getSizesInfo().buildScratchSize, m_scratchAlignment));
		}
		ensureScratch(largestScratchSize);

		VkDeviceSize usedScratchMemory = 0;
		size_t batchOffset = 0;
		for (size_t i = 0; i < numberOfStructures; ++i)
		{
			VkDeviceSize scratchSize = align(structures[i]->getSizesInfo().buildScratchSize, m_scratchAlignment);

			if (usedScratchMemory + scratchSize > m_scratchSize)
			{
				flush(batchOffset, i - batchOffset, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
				batchOffset = i;
				usedScratchMemory = 0;
			}

			structures[i]->fillBuildInfo(&buildInfo[i], buildRanges[i]);
			buildInfo[i].scratchData.deviceAddress = m_scratchAddress + usedScratchMemory;
			usedScratchMemory += scratchSize;
		}

		flush(batchOffset, numberOfStructures - batchOffset, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | ACCELERATION_STRUCTURE_TRACE_STAGES);
	}

	void AccelerationStructureBuilder::buildBottomLevelAccelerationStructures(VkCommandBuffer cmdList, BottomLevelAccelerationStructure** blasArray, size_t numberOfStructures)
	{
		build(cmdList, blasArray, numberOfStructures);
	}


	void AccelerationStructureBuilder::destroyBottomLevelAccelerationStructures(BottomLevelAccelerationStructure** structures, size_t numberOfStructures)
	{
		for (size_t blasInd = 0; blasInd < numberOfStructures; ++blasInd)
		{
			structures[blasInd]->deallocate();
			delete structures[blasInd];
		}
	}


	void AccelerationStructureBuilder::allocateTopLevelAccelerationStructures(const TopLevelAccelerationStructureDefinition* definitions, TopLevelAccelerationStructure** tlasArrayOut, size_t numberOfDefinitions)
	{
		for (size_t blasInd = 0; blasInd < numberOfDefinitions; ++blasInd)
		{
			const TopLevelAccelerationStructureDefinition& def = definitions[blasInd];
			TopLevelAccelerationStructure* tlas = new TopLevelAccelerationStructure(m_resourceMngr, def);
			tlas->allocate(VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
			tlasArrayOut[blasInd] = tlas;

		}
	}


	void AccelerationStructureBuilder::buildTopLevelAccelerationStructures(VkCommandBuffer cmdList, TopLevelAccelerationStructure** tlasArray, size_t numberOfStructures)
	{
		build(cmdList, tlasArray, numberOfStructures);
	}

	void AccelerationStructureBuilder::destroyTopLevelAccelerationStructures(TopLevelAccelerationStructure** structures, size_t numberOfStructures)
	{
		for (size_t tlasInd = 0; tlasInd < numberOfStructures; ++tlasInd)
		{
			structures[tlasInd]->deallocate();
			delete structures[tlasInd];
		}
	}

	void AccelerationStructureBuilder::freeScratch()
	{
		if (m_scratchBuffer.buffer != VK_NULL_HANDLE)
		{
			m_scratchBuffer.dealloc(m_resourceMngr);
			m_scratchAddress = 0;
			m_scratchSize = 0;
		}
		
	}
	void AccelerationStructureBuilder::allocateScratch(VkDeviceSize sizeInBytes)
	{
		//the address of the buffer can be less aligned than scratch addresses have to be
		m_scratchBuffer.alloc(m_resourceMngr, sizeInBytes + m_scratchAlignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
		m_scratchAddress = align(m_scratchBuffer.deviceAddress, m_scratchAlignment);
		m_scratchSize = sizeInBytes;
	}
	void AccelerationStructureBuilder::ensureScratch(VkDeviceSize sizeInBytes)
	{
		if (m_scratchSize < sizeInBytes)
		{
			freeScratch();
			allocateScratch(sizeInBytes);
		}
	}

}