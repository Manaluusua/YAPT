#include <Gfx/Vk/AccelerationStructureBuilderVk.h>
#include <Common/CommonUtilities.h>
#include <algorithm>
#include <Common/Vector.h>
#include <Gfx/Vk/AccelerationStructuresVk.h>
#include <Gfx/Vk/ResourceManagerVk.h>

namespace YAPT
{
	//ray queries are only used in compute shaders
	const VkPipelineStageFlags ACCELERATION_STRUCTURE_TRACE_STAGES = VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;

	AccelerationStructureBuilder::AccelerationStructureBuilder(ResourceManagerVk& resMngr, VkPhysicalDevice physicalDevice, size_t pipelineLength)
		:m_resourceMngr(resMngr),
		m_bottomLevelMemory(pipelineLength),
		m_scratchAddress(0)
	{
		VkPhysicalDeviceAccelerationStructurePropertiesKHR accelerationStructureProperties = {};
		accelerationStructureProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
		VkPhysicalDeviceProperties2 properties = {};
		properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		properties.pNext = &accelerationStructureProperties;
		vkGetPhysicalDeviceProperties2(physicalDevice, &properties);
		m_scratchAlignment = accelerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
	}

	AccelerationStructureBuilder::~AccelerationStructureBuilder()
	{
		m_bottomLevelMemory.destroyAllBlocks([this](SimpleBufferAllocationUtility& block) { block.dealloc(m_resourceMngr); });
		freeScratch();
	}

	void AccelerationStructureBuilder::startFrame()
	{
		m_bottomLevelMemory.startFrame([this](SimpleBufferAllocationUtility& block) { block.dealloc(m_resourceMngr); });
		if (m_scratchSize.startFrame())
		{
			freeScratch();
		}
	}

	void AccelerationStructureBuilder::allocateBottomLevelAccelerationStructures(const BottomLevelAccelerationStructureDefinition* definitions, BottomLevelAccelerationStructure** blasArrayOut, size_t numberOfDefinitions)
	{
		auto createBlock = [this](size_t sizeInBytes)
		{
			SimpleBufferAllocationUtility block;
			block.alloc(m_resourceMngr, sizeInBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, true);
			return block;
		};

		for (size_t blasInd = 0; blasInd < numberOfDefinitions; ++blasInd)
		{
			BottomLevelAccelerationStructure* blas = new BottomLevelAccelerationStructure(m_resourceMngr, definitions[blasInd]);
			const AccelerationStructureRange memory = m_bottomLevelMemory.allocate(blas->getSizesInfo().accelerationStructureSize, createBlock);
			blas->create(m_bottomLevelMemory.getBlockMemory(memory).buffer, memory);
			blasArrayOut[blasInd] = blas;
		}


	}

	void AccelerationStructureBuilder::build(VkCommandBuffer cmdList, const AccelerationStructureBuildVk* builds, size_t count)
	{
		if (count == 0) return;

		Vector<VkAccelerationStructureBuildGeometryInfoKHR> buildInfo(count);
		Vector<const VkAccelerationStructureBuildRangeInfoKHR*> buildRanges(count);

		auto addBarrier = [cmdList](VkPipelineStageFlags srcStages, VkPipelineStageFlags dstStages)
		{
			VkMemoryBarrier barrier = {};
			barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
			barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
			barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
			vkCmdPipelineBarrier(cmdList, srcStages, dstStages, 0, 1, &barrier, 0, nullptr, 0, nullptr);
		};

		auto flush = [&](size_t entryOffset, size_t entryCount, VkPipelineStageFlags dstStages)
		{
			m_resourceMngr.getVkExtFuncs().vkCmdBuildAccelerationStructuresKHR(cmdList, (uint32_t)entryCount, buildInfo.data() + entryOffset, buildRanges.data() + entryOffset);

			//the next build reads the structures and writes to the same scratch memory
			addBarrier(VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, dstStages);
		};

		VkDeviceSize largestScratchSize = 0;
		VkDeviceSize totalScratchSize = 0;
		for (size_t i = 0; i < count; ++i)
		{
			VkDeviceSize scratchSize = align(builds[i].scratchSizeInBytes, m_scratchAlignment);
			largestScratchSize = std::max(largestScratchSize, scratchSize);
			totalScratchSize += scratchSize;
		}
		if (m_scratchSize.require(largestScratchSize, totalScratchSize))
		{
			freeScratch();
			//the address of the buffer can be less aligned than scratch addresses have to be
			m_scratchBuffer.alloc(m_resourceMngr, m_scratchSize.get() + m_scratchAlignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, true);
			m_scratchAddress = align(m_scratchBuffer.deviceAddress, m_scratchAlignment);
		}

		//earlier work may still trace the structures or use the scratch memory
		addBarrier(VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | ACCELERATION_STRUCTURE_TRACE_STAGES, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);

		VkDeviceSize usedScratchMemory = 0;
		size_t batchOffset = 0;
		for (size_t i = 0; i < count; ++i)
		{
			VkDeviceSize scratchSize = align(builds[i].scratchSizeInBytes, m_scratchAlignment);

			if (usedScratchMemory + scratchSize > m_scratchSize.get())
			{
				flush(batchOffset, i - batchOffset, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
				batchOffset = i;
				usedScratchMemory = 0;
			}

			buildInfo[i] = builds[i].info;
			buildRanges[i] = builds[i].ranges;
			buildInfo[i].scratchData.deviceAddress = m_scratchAddress + usedScratchMemory;
			usedScratchMemory += scratchSize;
		}

		flush(batchOffset, count - batchOffset, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | ACCELERATION_STRUCTURE_TRACE_STAGES);
	}

	void AccelerationStructureBuilder::buildBottomLevelAccelerationStructures(VkCommandBuffer cmdList, const BottomLevelAccelerationStructureBuild* builds, size_t numberOfBuilds)
	{
		Vector<AccelerationStructureBuildVk> nativeBuilds;
		nativeBuilds.reserve(numberOfBuilds);
		for (size_t i = 0; i < numberOfBuilds; ++i)
		{
			nativeBuilds.push_back(native(builds[i].blas)->getBuild(builds[i].refit));
		}
		build(cmdList, nativeBuilds.data(), nativeBuilds.size());
	}


	void AccelerationStructureBuilder::destroyBottomLevelAccelerationStructures(BottomLevelAccelerationStructure** structures, size_t numberOfStructures)
	{
		for (size_t blasInd = 0; blasInd < numberOfStructures; ++blasInd)
		{
			m_bottomLevelMemory.free(structures[blasInd]->getMemory());
			structures[blasInd]->destroy();
			delete structures[blasInd];
		}
	}


	TopLevelAccelerationStructure* AccelerationStructureBuilder::allocateTopLevelAccelerationStructure(size_t maxInstanceCount, uint32_t queueFamilyIndex)
	{
		return new TopLevelAccelerationStructure(m_resourceMngr, maxInstanceCount, queueFamilyIndex);
	}


	void AccelerationStructureBuilder::buildTopLevelAccelerationStructure(VkCommandBuffer cmdList, TopLevelAccelerationStructure* tlas, size_t instanceCount)
	{
		AccelerationStructureBuildVk topLevelBuild = tlas->getBuild(instanceCount);
		build(cmdList, &topLevelBuild, 1);
	}

	void AccelerationStructureBuilder::destroyTopLevelAccelerationStructures(TopLevelAccelerationStructure** structures, size_t numberOfStructures)
	{
		for (size_t tlasInd = 0; tlasInd < numberOfStructures; ++tlasInd)
		{
			structures[tlasInd]->destroy();
			delete structures[tlasInd];
		}
	}

	void AccelerationStructureBuilder::freeScratch()
	{
		if (m_scratchBuffer.buffer != VK_NULL_HANDLE)
		{
			m_scratchBuffer.dealloc(m_resourceMngr);
			m_scratchAddress = 0;
		}
	}

}
