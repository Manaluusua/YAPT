#ifndef YAPT_DX12_ACCELERATIONSTRUCTUREBUILDER_H
#define YAPT_DX12_ACCELERATIONSTRUCTUREBUILDER_H

#include <Gfx/Dx12/Dx12CommonIncludes.h>
#include <Gfx/GfxTypes.h>
#include <Gfx/Common/AccelerationStructureMemory.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>
#include <Common/Vector.h>

namespace YAPT
{
	class ResourceManagerDx12;

	struct AccelerationStructureBufferDx12
	{
		D3D12_GPU_VIRTUAL_ADDRESS getAddress() const { return resource->GetGPUVirtualAddress(); }

		RCPtr<ID3D12Resource> resource;
		Allocation* allocation = nullptr;
	};

	struct BottomLevelAccelerationStructureDx12
	{
		Vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometries;
		AccelerationStructureRange memory;
		D3D12_GPU_VIRTUAL_ADDRESS address;
		UINT64 scratchSizeInBytes;
		UINT64 refitScratchSizeInBytes;
		bool allowUpdate;
	};

	struct TopLevelAccelerationStructureDx12
	{
		BufferViewDx12 accelerationStructure;
		AccelerationStructureBufferDx12 memory;
		AccelerationStructureBufferDx12 instances;
		size_t maxInstanceCount;
		UINT64 scratchSizeInBytes;
	};

	class AccelerationStructureBuilder
	{
	public:

		AccelerationStructureBuilder(ResourceManagerDx12& resMngr);
		~AccelerationStructureBuilder();

		//after the wait for the oldest frame in flight
		void startFrame();

		void allocateBottomLevelAccelerationStructures( const BottomLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, BottomLevelAccelerationStructureDx12** blasArrayOut);
		void buildBottomLevelAccelerationStructures(GraphicsCommandListDx12* cmdList, const BottomLevelAccelerationStructureBuild* builds, size_t numberOfBuilds);
		void destroyBottomLevelAccelerationStructures(BottomLevelAccelerationStructureDx12** structures, size_t numberOfStructures);

		TopLevelAccelerationStructureDx12* allocateTopLevelAccelerationStructure(size_t maxInstanceCount);
		void setTopLevelAccelerationStructureInstances(TopLevelAccelerationStructureDx12* tlas, size_t firstInstance, const AccelerationStructureInstanceDefinition* definitions, size_t count);
		void buildTopLevelAccelerationStructure(GraphicsCommandListDx12* cmdList, TopLevelAccelerationStructureDx12* tlas, size_t instanceCount);
		void destroyTopLevelAccelerationStructures(TopLevelAccelerationStructureDx12** structures, size_t numberOfStructures);

	private:

		struct Build
		{
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs;
			D3D12_GPU_VIRTUAL_ADDRESS destination; //also the source of a refit
			UINT64 scratchSizeInBytes;
		};

		void build(GraphicsCommandListDx12* cmdList, const Build* builds, size_t count);

		AccelerationStructureBufferDx12 createBuffer(UINT64 sizeInBytes, D3D12_RESOURCE_FLAGS usageFlags, D3D12_RESOURCE_STATES initialState, bool ownMemory = false);
		void destroyBuffer(AccelerationStructureBufferDx12& buffer);

		ResourceManagerDx12& m_resourceMngr;
		AccelerationStructureMemory<AccelerationStructureBufferDx12> m_bottomLevelMemory;
		AccelerationStructureBufferDx12 m_scratch;
		AccelerationStructureScratchSize m_scratchSize;
	};
}


#endif
