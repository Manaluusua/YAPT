#pragma once
#include <Common/CoalescingRangeAllocator.h>
#include <Common/Vector.h>

#include <Math/Math.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Renderer/Shared/MeshManager.h>
namespace YAPT
{

	struct MeshEntryGPU
	{
		uvec2p positionBuffer;
		uvec2p indexBuffer;
		uvec2p normalBuffer;
		uvec2p tangentBuffer;
		uvec2p uvBuffer;
		uint32_t indexCount;
		uint32_t meshletOffset; // first entry in the meshlet buffer
		uint32_t meshletCount;
		uint32_t pad0;
		uint32_t pad1;
		uint32_t pad2;
		vec3p boundsMin;
		uint32_t pad3;
		vec3p boundsMax;
		uint32_t pad4;
	};
	static_assert(sizeof(MeshEntryGPU) == 96, "MeshEntryGPU must match the HLSL layout");

	class CRenderer;
	//every mesh keeps its place in the mesh entry and meshlet buffers for its whole life, the meshlets only move when their number changes
	class BindlessMeshManager
	{
	public:
		BindlessMeshManager();
		~BindlessMeshManager();

		void init(CRenderer* renderer);
		void update();
		void shutdown();

		BufferViewHandle getBufferViewHandle() const { return m_gpuBuffer.getBufferViewHandle(); }
		BufferViewHandle getMeshletBufferViewHandle() const { return m_meshletBuffer.getBufferViewHandle(); }

		size_t getEntryIndexForMeshIdAndSubmesh(MeshIndex id, size_t submeshIndex) { return m_meshRanges[id].entries.offset + submeshIndex; }

	private:
		struct Range
		{
			size_t offset = 0;
			size_t count = 0;
		};

		struct MeshRanges
		{
			Range entries;
			Range meshlets;
		};

		void syncMeshStateToGPU();
		void resizeRange(CoalescingRangeAllocator& allocator, Range& range, size_t count);
		template<typename T, typename WriteMesh>
		void uploadMeshes(DynamicSizeGpuBufferHelper<T>& buffer, const char* bufferName, const CoalescingRangeAllocator& allocator, Range MeshRanges::* rangeOfMesh,
			const MeshIndex* changedMeshes, size_t changedMeshCount, bool writeEverything, const WriteMesh& writeMesh);

		CRenderer* m_renderer;
		DynamicSizeGpuBufferHelper<MeshEntryGPU> m_gpuBuffer;
		DynamicSizeGpuBufferHelper<MeshletDefinition> m_meshletBuffer;
		CoalescingRangeAllocator m_entryAllocator;
		CoalescingRangeAllocator m_meshletAllocator;
		Vector<MeshRanges> m_meshRanges; //by mesh id
		uint64_t m_syncedVersion = 0;
	};
}