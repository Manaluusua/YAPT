#pragma once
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

		size_t getEntryIndexForMeshIdAndSubmesh(MeshIndex id, size_t submeshIndex) { return m_meshIDToBufferIndex[id] + submeshIndex; }

	private:

		void syncMeshStateToGPU();
		CRenderer* m_renderer;
		DynamicSizeGpuBufferHelper<MeshEntryGPU> m_gpuBuffer;
		DynamicSizeGpuBufferHelper<MeshletDefinition> m_meshletBuffer;
		Vector<size_t> m_meshIDToBufferIndex;
		uint64_t m_syncedVersion = 0;
	};
}