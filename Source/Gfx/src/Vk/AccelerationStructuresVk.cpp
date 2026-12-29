#include <Gfx/Vk/AccelerationStructuresVk.h>
#include <Common/CommonUtilities.h>
#include <Gfx/Vk/ResourceManagerVk.h>
#include <Gfx/Vk/YaptToVkConversions.h>
#include <Gfx/Vk/ResourceHandlesVk.h>

#include <Common/Vector.h>

namespace YAPT
{
	static VkAccelerationStructureBuildGeometryInfoKHR createBuildInfo(VkAccelerationStructureTypeKHR type, VkBuildAccelerationStructureFlagsKHR flags, const VkAccelerationStructureGeometryKHR* geometries, size_t geometryCount)
	{
		VkAccelerationStructureBuildGeometryInfoKHR buildInfo{};
		buildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
		buildInfo.type = type;
		buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
		buildInfo.flags = flags;
		buildInfo.geometryCount = (uint32_t)geometryCount;
		buildInfo.pGeometries = geometries;
		return buildInfo;
	}

	static VkAccelerationStructureBuildSizesInfoKHR getBuildSizes(ResourceManagerVk& resMngr, const VkAccelerationStructureBuildGeometryInfoKHR& buildInfo, const uint32_t* primitiveCounts)
	{
		VkAccelerationStructureBuildSizesInfoKHR sizes{};
		sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
		resMngr.getVkExtFuncs().vkGetAccelerationStructureBuildSizesKHR(resMngr.getDevice(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &buildInfo, primitiveCounts, &sizes);
		return sizes;
	}

	static VkAccelerationStructureKHR createAccelerationStructure(ResourceManagerVk& resMngr, VkAccelerationStructureTypeKHR type, VkBuffer buffer, VkDeviceSize offsetInBytes, VkDeviceSize sizeInBytes)
	{
		VkAccelerationStructureCreateInfoKHR createInfo = {};
		createInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
		createInfo.type = type;
		createInfo.buffer = buffer;
		createInfo.offset = offsetInBytes;
		createInfo.size = sizeInBytes;

		VkAccelerationStructureKHR accStruct = VK_NULL_HANDLE;
		VkResult res = resMngr.getVkExtFuncs().vkCreateAccelerationStructureKHR(resMngr.getDevice(), &createInfo, VK_ALLOC_CB, &accStruct);
		checkVkResult(res);
		return accStruct;
	}


	//Bottom level acceleration structure
	BottomLevelAccelerationStructure::BottomLevelAccelerationStructure(ResourceManagerVk& resMngr, const BottomLevelAccelerationStructureDefinition& def)
		:m_resMngr(resMngr),
		m_accStruct(VK_NULL_HANDLE),
		m_address(0),
		m_flags(VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR)
	{
		if (def.allowUpdate)
		{
			m_flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
		}

		m_geometries.resize(def.geometryDefinitionCount);
		m_buildRanges.resize(def.geometryDefinitionCount);
		Vector<uint32_t> primitiveCounts(def.geometryDefinitionCount);

		for (size_t i = 0; i < def.geometryDefinitionCount; ++i)
		{
			const AccelerationStructureGeometryDefinition& geoDef = def.geometryDefinitions[i];

			// Describe buffer as array of VertexObj.
			VkAccelerationStructureGeometryTrianglesDataKHR triangles = {};
			triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
			triangles.vertexFormat = yaptFormatToVk(geoDef.vertexFormat);
			triangles.vertexData.deviceAddress = m_resMngr.GetDeviceAddress(native(geoDef.vertexBuffer)->buffer) + geoDef.vertexBufferOffsetInBytes;
			triangles.vertexStride = geoDef.vertexStrideInBytes;
			triangles.indexType = yaptFormatToVkIndex(geoDef.indexFormat);
			triangles.indexData.deviceAddress = m_resMngr.GetDeviceAddress(native(geoDef.indexBuffer)->buffer) + geoDef.indexBufferOffsetInBytes;

			triangles.maxVertex = (uint32_t)geoDef.vertexCount-1;

			if (geoDef.worldMatrixBuffer)
			{
				triangles.transformData.deviceAddress = m_resMngr.GetDeviceAddress(native(geoDef.worldMatrixBuffer)->buffer) + geoDef.worldMatrixBufferOffsetInBytes;
			}

			VkAccelerationStructureGeometryKHR& asGeom = m_geometries[i];
			asGeom = {};
			asGeom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
			asGeom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
			asGeom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
			asGeom.geometry.triangles = triangles;

			VkAccelerationStructureBuildRangeInfoKHR& range = m_buildRanges[i];
			range = {};
			range.primitiveCount = (uint32_t)geoDef.indexCount / 3;
			primitiveCounts[i] = range.primitiveCount;
		}

		m_sizesInfo = getBuildSizes(m_resMngr, createBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, m_flags, m_geometries.data(), m_geometries.size()), primitiveCounts.data());
	}

	void BottomLevelAccelerationStructure::create(VkBuffer buffer, const AccelerationStructureRange& memory)
	{
		assert(m_accStruct == VK_NULL_HANDLE);

		m_memory = memory;
		m_accStruct = createAccelerationStructure(m_resMngr, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, buffer, memory.offsetInBytes, m_sizesInfo.accelerationStructureSize);

		VkAccelerationStructureDeviceAddressInfoKHR addressInfo{};
		addressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
		addressInfo.accelerationStructure = m_accStruct;
		m_address = m_resMngr.getVkExtFuncs().vkGetAccelerationStructureDeviceAddressKHR(m_resMngr.getDevice(), &addressInfo);
	}

	void BottomLevelAccelerationStructure::destroy()
	{
		assert(m_accStruct != VK_NULL_HANDLE);
		m_resMngr.deferredDestroyVkResource(m_accStruct);
		m_accStruct = VK_NULL_HANDLE;
	}

	AccelerationStructureBuildVk BottomLevelAccelerationStructure::getBuild(bool refit) const
	{
		assert(!refit || (m_flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR));

		AccelerationStructureBuildVk build;
		build.info = createBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, m_flags, m_geometries.data(), m_geometries.size());
		build.info.dstAccelerationStructure = m_accStruct;
		build.ranges = m_buildRanges.data();
		build.scratchSizeInBytes = m_sizesInfo.buildScratchSize;
		if (refit)
		{
			build.info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
			build.info.srcAccelerationStructure = m_accStruct;
			build.scratchSizeInBytes = m_sizesInfo.updateScratchSize;
		}
		return build;
	}




	//Top level acceleration structure

	TopLevelAccelerationStructure::TopLevelAccelerationStructure(ResourceManagerVk& resMngr, size_t maxInstanceCount, uint32_t queueFamilyIndex)
		:m_resMngr(resMngr),
		m_maxInstanceCount(maxInstanceCount),
		m_accStructGeometry{},
		m_buildRange{}
	{
		assert(maxInstanceCount > 0);

		const BufferDesc instancesDesc(RESOURCE_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT | RESOURCE_USAGE_COPY_DESTINATION, maxInstanceCount * sizeof(VkAccelerationStructureInstanceKHR));
		m_instances = m_resMngr.createBuffer(instancesDesc, ResourceStateDescription::defaultInitialResourceState(), queueFamilyIndex, "Top level instances");

		m_accStructGeometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
		m_accStructGeometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
		m_accStructGeometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
		m_accStructGeometry.geometry.instances.data.deviceAddress = m_resMngr.GetDeviceAddress(m_instances->buffer);
		m_accStructGeometry.geometry.instances.arrayOfPointers = VK_FALSE;

		const uint32_t instanceCount = (uint32_t)maxInstanceCount;
		m_sizesInfo = getBuildSizes(m_resMngr, createBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, &m_accStructGeometry, 1), &instanceCount);
		m_accStructBuffer.alloc(m_resMngr, m_sizesInfo.accelerationStructureSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
		m_accStruct = createAccelerationStructure(m_resMngr, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, m_accStructBuffer.buffer, 0, m_sizesInfo.accelerationStructureSize);
	}

	void TopLevelAccelerationStructure::destroy()
	{
		assert(m_accStruct != VK_NULL_HANDLE);

		m_accStructBuffer.dealloc(m_resMngr);
		m_resMngr.destroyBuffer(m_instances);
		m_instances = nullptr;

		m_resMngr.deferredDestroyVkResource(m_accStruct);
		m_accStruct = VK_NULL_HANDLE;
	}

	void TopLevelAccelerationStructure::setInstances(size_t firstInstance, const AccelerationStructureInstanceDefinition* definitions, size_t count)
	{
		assert(count > 0 && firstInstance + count <= m_maxInstanceCount);

		constexpr size_t STRIDE = sizeof(VkAccelerationStructureInstanceKHR);
		char* target = static_cast<char*>(m_resMngr.mapUpload(m_instances, firstInstance * STRIDE, count * STRIDE, GpuUploadStage::DURING_RENDER));
		for (size_t i = 0; i < count; ++i)
		{
			const AccelerationStructureInstanceDefinition& definition = definitions[i];
			//filled here first, setting bit fields in upload memory would read from it
			VkAccelerationStructureInstanceKHR instance;
			memcpy(instance.transform.matrix, definition.instanceToWorld, sizeof(instance.transform.matrix));
			instance.instanceCustomIndex = definition.instanceID;
			instance.mask = definition.instanceMask;
			instance.instanceShaderBindingTableRecordOffset = (uint32_t)definition.hitGroupShaderTableOffset;
			instance.flags = definition.forceNonOpaque ? VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR : 0;
			instance.accelerationStructureReference = native(definition.blas)->getAccelerationStructureDeviceAddress();
			memcpy(target + i * STRIDE, &instance, STRIDE);
		}
	}

	AccelerationStructureBuildVk TopLevelAccelerationStructure::getBuild(size_t instanceCount)
	{
		assert(instanceCount <= m_maxInstanceCount);
		m_buildRange.primitiveCount = (uint32_t)instanceCount;

		AccelerationStructureBuildVk build;
		build.info = createBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, &m_accStructGeometry, 1);
		build.info.dstAccelerationStructure = m_accStruct;
		build.ranges = &m_buildRange;
		build.scratchSizeInBytes = m_sizesInfo.buildScratchSize;
		return build;
	}
}
