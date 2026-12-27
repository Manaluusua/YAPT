#ifndef YAPT_DX12_ACCELERATIONSTRUCTUREBUILDER_H
#define YAPT_DX12_ACCELERATIONSTRUCTUREBUILDER_H

#include <Gfx/Dx12/Dx12CommonIncludes.h>
#include <Gfx/GfxTypes.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>
#include <Common/Vector.h>

namespace YAPT
{
	class ResourceManagerDx12;
	struct BottomLevelAccelerationStructureDx12
	{
		Vector<AccelerationStructureGeometryDefinition> definitions;
		RCPtr<ID3D12Resource> accelerationStructure;
		Allocation* allocation;
	};

	struct TopLevelAccelerationStructureDx12
	{
		Vector<AccelerationStructureInstanceDefinition> definitions;
		BufferViewDx12 accelerationStructure;
		Allocation* allocation;
	};
	class AccelerationStructureBuilder
	{
	public:

		AccelerationStructureBuilder(ResourceManagerDx12& resMngr);

		void allocateBottomLevelAccelerationStructures( const BottomLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, BottomLevelAccelerationStructureDx12** blasArrayOut);
		void buildBottomLevelAccelerationStructures(GraphicsCommandListDx12* cmdList, BottomLevelAccelerationStructureDx12** blasArrayOut, size_t numberOfDefinitions);
		void destroyBottomLevelAccelerationStructures(BottomLevelAccelerationStructureDx12** structures, size_t numberOfStructures);

		void allocateTopLevelAccelerationStructures(const TopLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, TopLevelAccelerationStructureDx12** tlasArray);
		void buildTopLevelAccelerationStructures(GraphicsCommandListDx12* cmdList, TopLevelAccelerationStructureDx12** tlasArrayOut, size_t numberOfDefinitions);
		void destroyTopLevelAccelerationStructures(TopLevelAccelerationStructureDx12** structures, size_t numberOfStructures);

	private:

		ResourceManagerDx12& m_resourceMngr;
	};
}


#endif