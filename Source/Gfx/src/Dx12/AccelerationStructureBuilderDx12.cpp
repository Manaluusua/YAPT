#include <Gfx/Dx12/AccelerationStructureBuilderDx12.h>
#include <Gfx/Dx12/YaptToDx12Conversions.h>
#include <Gfx/Dx12/ResourceManagerDx12.h>
#include <Common/CommonUtilities.h>
#include <Common/Vector.h>
#include <algorithm>

namespace YAPT
{
	static constexpr UINT64 SCRATCH_ALIGNMENT = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;

	static D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS createInputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE type, size_t count)
	{
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
		inputs.Type = type;
		inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
		inputs.NumDescs = static_cast<UINT>(count);
		inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		return inputs;
	}

	static D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS createInputs(const BottomLevelAccelerationStructureDx12& blas)
	{
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = createInputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL, blas.geometries.size());
		inputs.pGeometryDescs = blas.geometries.data();
		if (blas.allowUpdate)
		{
			inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
		}
		return inputs;
	}

	static D3D12_RAYTRACING_GEOMETRY_DESC createGeometryDesc(const AccelerationStructureGeometryDefinition& geomDef)
	{
		D3D12_GPU_VIRTUAL_ADDRESS transformAddress = NULL;
		if (geomDef.worldMatrixBuffer)
		{
			transformAddress = native(geomDef.worldMatrixBuffer)->resource->GetGPUVirtualAddress() + geomDef.worldMatrixBufferOffsetInBytes;
		}

		D3D12_RAYTRACING_GEOMETRY_DESC geomDesc = {};
		geomDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
		geomDesc.Triangles.Transform3x4 = transformAddress;
		geomDesc.Triangles.VertexBuffer.StartAddress = native(geomDef.vertexBuffer)->resource->GetGPUVirtualAddress() + geomDef.vertexBufferOffsetInBytes;
		geomDesc.Triangles.VertexBuffer.StrideInBytes = geomDef.vertexStrideInBytes;
		geomDesc.Triangles.VertexFormat = yaptToDx12Format(geomDef.vertexFormat);
		geomDesc.Triangles.VertexCount = static_cast<UINT>(geomDef.vertexCount);
		geomDesc.Triangles.IndexBuffer = native(geomDef.indexBuffer)->resource->GetGPUVirtualAddress() + geomDef.indexBufferOffsetInBytes;
		geomDesc.Triangles.IndexCount = static_cast<UINT>(geomDef.indexCount);
		geomDesc.Triangles.IndexFormat = yaptToDx12Format(geomDef.indexFormat);
		geomDesc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
		return geomDesc;
	}

	//of all resources, which includes accesses by earlier frames
	static void addUavBarrier(GraphicsCommandListDx12* cmdList)
	{
		D3D12_RESOURCE_BARRIER barrier = {};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		cmdList->ResourceBarrier(1, &barrier);
	}


	AccelerationStructureBuilder::AccelerationStructureBuilder(ResourceManagerDx12& resMngr)
		:m_resourceMngr(resMngr),
		m_bottomLevelMemory(resMngr.getPipelineLength())
	{

	}

	AccelerationStructureBuilder::~AccelerationStructureBuilder()
	{
		m_bottomLevelMemory.destroyAllBlocks([this](AccelerationStructureBufferDx12& block) { destroyBuffer(block); });
		destroyBuffer(m_scratch);
	}

	void AccelerationStructureBuilder::startFrame()
	{
		m_bottomLevelMemory.startFrame([this](AccelerationStructureBufferDx12& block) { destroyBuffer(block); });
		if (m_scratchSize.startFrame())
		{
			destroyBuffer(m_scratch);
		}
	}

	AccelerationStructureBufferDx12 AccelerationStructureBuilder::createBuffer(UINT64 sizeInBytes, D3D12_RESOURCE_FLAGS usageFlags, D3D12_RESOURCE_STATES initialState, bool ownMemory)
	{
		D3D12_RESOURCE_DESC resourceDesc = {};
		resourceDesc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
		resourceDesc.DepthOrArraySize = 1;
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		resourceDesc.Flags = usageFlags;
		resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
		resourceDesc.Height = 1;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		resourceDesc.MipLevels = 1;
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.SampleDesc.Quality = 0;
		resourceDesc.Width = sizeInBytes;

		AccelerationStructureBufferDx12 buffer;
		buffer.allocation = m_resourceMngr.allocate(resourceDesc, D3D12_HEAP_TYPE_DEFAULT, initialState, nullptr, IID_PPV_ARGS(&buffer.resource), ownMemory);
		return buffer;
	}

	void AccelerationStructureBuilder::destroyBuffer(AccelerationStructureBufferDx12& buffer)
	{
		if (!buffer.resource) return;

		m_resourceMngr.addToPendingDestructionList(buffer.resource.get());
		m_resourceMngr.addToPendingDestructionList(buffer.allocation);
		buffer = AccelerationStructureBufferDx12();
	}

	void AccelerationStructureBuilder::build(GraphicsCommandListDx12* cmdList, const Build* builds, size_t count)
	{
		if (count == 0) return;

		UINT64 largestScratchSize = 0;
		UINT64 totalScratchSize = 0;
		for (size_t i = 0; i < count; ++i)
		{
			UINT64 scratchSize = align(builds[i].scratchSizeInBytes, SCRATCH_ALIGNMENT);
			largestScratchSize = std::max(largestScratchSize, scratchSize);
			totalScratchSize += scratchSize;
		}
		if (m_scratchSize.require(largestScratchSize, totalScratchSize))
		{
			destroyBuffer(m_scratch);
			m_scratch = createBuffer(m_scratchSize.get(), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON, true);
		}

		//earlier work may still trace the structures or use the scratch memory
		addUavBarrier(cmdList);
		UINT64 scratchOffset = 0;
		for (size_t i = 0; i < count; ++i)
		{
			UINT64 scratchSize = align(builds[i].scratchSizeInBytes, SCRATCH_ALIGNMENT);
			if (scratchOffset + scratchSize > m_scratchSize.get())
			{
				addUavBarrier(cmdList);
				scratchOffset = 0;
			}

			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
			desc.Inputs = builds[i].inputs;
			desc.DestAccelerationStructureData = builds[i].destination;
			if (desc.Inputs.Flags & D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE)
			{
				desc.SourceAccelerationStructureData = builds[i].destination;
			}
			desc.ScratchAccelerationStructureData = m_scratch.getAddress() + scratchOffset;
			cmdList->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
			scratchOffset += scratchSize;
		}
		addUavBarrier(cmdList);
	}

	void AccelerationStructureBuilder::allocateBottomLevelAccelerationStructures(const BottomLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, BottomLevelAccelerationStructureDx12** blasArrayOut)
	{
		auto createBlock = [this](size_t sizeInBytes)
		{
			return createBuffer(sizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, true);
		};

		for (size_t i = 0; i < numberOfDefinitions; ++i)
		{
			const BottomLevelAccelerationStructureDefinition& definition = definitions[i];
			BottomLevelAccelerationStructureDx12* blas = new BottomLevelAccelerationStructureDx12;
			blas->allowUpdate = definition.allowUpdate;
			blas->geometries.reserve(definition.geometryDefinitionCount);
			for (size_t k = 0; k < definition.geometryDefinitionCount; ++k)
			{
				blas->geometries.push_back(createGeometryDesc(definition.geometryDefinitions[k]));
			}

			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = createInputs(*blas);
			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
			m_resourceMngr.getDevice().GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuildInfo);

			blas->memory = m_bottomLevelMemory.allocate(prebuildInfo.ResultDataMaxSizeInBytes, createBlock);
			blas->address = m_bottomLevelMemory.getBlockMemory(blas->memory).getAddress() + blas->memory.offsetInBytes;
			blas->scratchSizeInBytes = prebuildInfo.ScratchDataSizeInBytes;
			blas->refitScratchSizeInBytes = prebuildInfo.UpdateScratchDataSizeInBytes;
			blasArrayOut[i] = blas;
		}
	}

	void AccelerationStructureBuilder::buildBottomLevelAccelerationStructures(GraphicsCommandListDx12* cmdList, const BottomLevelAccelerationStructureBuild* builds, size_t numberOfBuilds)
	{
		Vector<Build> nativeBuilds;
		nativeBuilds.reserve(numberOfBuilds);
		for (size_t i = 0; i < numberOfBuilds; ++i)
		{
			const BottomLevelAccelerationStructureDx12& blas = *native(builds[i].blas);
			assert(blas.allowUpdate || !builds[i].refit);

			Build nativeBuild = { createInputs(blas), blas.address, builds[i].refit ? blas.refitScratchSizeInBytes : blas.scratchSizeInBytes };
			if (builds[i].refit)
			{
				nativeBuild.inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
			}
			nativeBuilds.push_back(nativeBuild);
		}
		build(cmdList, nativeBuilds.data(), nativeBuilds.size());
	}

	void AccelerationStructureBuilder::destroyBottomLevelAccelerationStructures(BottomLevelAccelerationStructureDx12** structures, size_t numberOfStructures)
	{
		for (size_t i = 0; i < numberOfStructures; ++i)
		{
			m_bottomLevelMemory.free(structures[i]->memory);
			delete structures[i];
		}
	}


	TopLevelAccelerationStructureDx12* AccelerationStructureBuilder::allocateTopLevelAccelerationStructure(size_t maxInstanceCount)
	{
		assert(maxInstanceCount > 0);

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = createInputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL, maxInstanceCount);
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
		m_resourceMngr.getDevice().GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuildInfo);

		TopLevelAccelerationStructureDx12* tlas = new TopLevelAccelerationStructureDx12;
		tlas->memory = createBuffer(prebuildInfo.ResultDataMaxSizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
		tlas->instances = createBuffer(maxInstanceCount * sizeof(D3D12_RAYTRACING_INSTANCE_DESC), D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON);
		tlas->maxInstanceCount = maxInstanceCount;
		tlas->scratchSizeInBytes = prebuildInfo.ScratchDataSizeInBytes;

		tlas->accelerationStructure.resource = tlas->memory.resource;
		BufferViewDesc& viewDesc = tlas->accelerationStructure.desc;
		viewDesc.offsetInBytes = 0;
		viewDesc.nonStructuredFormat = ResourceFormat::UNKNOWN;
		viewDesc.sizeInBytes = prebuildInfo.ResultDataMaxSizeInBytes;
		viewDesc.structureStrideInBytes = prebuildInfo.ResultDataMaxSizeInBytes;
		return tlas;
	}

	void AccelerationStructureBuilder::setTopLevelAccelerationStructureInstances(TopLevelAccelerationStructureDx12* tlas, size_t firstInstance, const AccelerationStructureInstanceDefinition* definitions, size_t count)
	{
		assert(count > 0 && firstInstance + count <= tlas->maxInstanceCount);

		constexpr size_t STRIDE = sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
		char* target = static_cast<char*>(m_resourceMngr.mapCopyRangeFromUploadHeap(tlas->instances.resource.get(), firstInstance * STRIDE, count * STRIDE, GpuUploadStage::DURING_RENDER));
		for (size_t i = 0; i < count; ++i)
		{
			const AccelerationStructureInstanceDefinition& definition = definitions[i];
			//filled here first, setting bit fields in upload memory would read from it
			D3D12_RAYTRACING_INSTANCE_DESC desc;
			memcpy(desc.Transform, definition.instanceToWorld, sizeof(desc.Transform));
			desc.InstanceID = definition.instanceID;
			desc.InstanceMask = definition.instanceMask;
			desc.InstanceContributionToHitGroupIndex = static_cast<UINT>(definition.hitGroupShaderTableOffset);
			desc.Flags = definition.forceNonOpaque ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE : D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
			desc.AccelerationStructure = native(definition.blas)->address;
			memcpy(target + i * STRIDE, &desc, STRIDE);
		}
	}

	void AccelerationStructureBuilder::buildTopLevelAccelerationStructure(GraphicsCommandListDx12* cmdList, TopLevelAccelerationStructureDx12* tlas, size_t instanceCount)
	{
		assert(instanceCount <= tlas->maxInstanceCount);

		Build topLevelBuild;
		topLevelBuild.inputs = createInputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL, instanceCount);
		topLevelBuild.inputs.InstanceDescs = tlas->instances.getAddress();
		topLevelBuild.destination = tlas->memory.getAddress();
		topLevelBuild.scratchSizeInBytes = tlas->scratchSizeInBytes;
		build(cmdList, &topLevelBuild, 1);
	}

	void AccelerationStructureBuilder::destroyTopLevelAccelerationStructures(TopLevelAccelerationStructureDx12** structures, size_t numberOfStructures)
	{
		for (size_t i = 0; i < numberOfStructures; ++i)
		{
			destroyBuffer(structures[i]->memory);
			destroyBuffer(structures[i]->instances);
			delete structures[i];
		}
	}
}
