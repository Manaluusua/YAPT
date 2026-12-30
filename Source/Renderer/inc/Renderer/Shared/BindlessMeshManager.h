#pragma once
#include <Common/CoalescingRangeAllocator.h>
#include <Common/Vector.h>

#include <Math/Math.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Renderer/Shared/MeshManager.h>
#include <Renderer/Shared/PoseSlotInternal.h>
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
		uint32_t poseSlot; // slot id + 1, 0 for meshes
		uvec2p previousPositionBuffer; // positions before the slot was skinned last, invalid for meshes
		vec3p boundsMin;
		uint32_t skinnedFrame; // PoseSlotInternal::getSkinnedFrame, 0xFFFFFFFF for meshes
		vec3p boundsMax;
		uint32_t pad4;
	};
	static_assert(sizeof(MeshEntryGPU) == 96, "MeshEntryGPU must match the HLSL layout");

	//a vertex stream as in MeshEntryGPU, starting at firstVertex
	uvec2p packVertexStream(const MeshInternal& mesh, const AttributeMapping& mapping, size_t firstVertex);

	class CRenderer;
	struct RenderObjectPose;
	//every mesh and pose slot keeps its place in the mesh entry and meshlet buffers for its whole life, the meshlets only move when their number changes.
	//a slot has one entry per submesh of its meshes, in their order, and the meshlets in the order of the entries.
	//the skinning pass writes into both buffers, so no render graph other than its own may bind them in a slot
	class BindlessMeshManager
	{
	public:
		struct Range
		{
			size_t offset = 0;
			size_t count = 0;
		};

		struct OwnerRanges
		{
			Range entries;
			Range meshlets;
		};

		BindlessMeshManager();
		~BindlessMeshManager();

		void init(CRenderer* renderer);
		void update();
		void shutdown();

		BufferViewHandle getBufferViewHandle() const { return m_gpuBuffer.getBufferViewHandle(); }
		BufferViewHandle getMeshletBufferViewHandle() const { return m_meshletBuffer.getBufferViewHandle(); }

		BufferHandle getBufferHandle() const { return m_gpuBuffer.getBufferHandle(); }
		BufferHandle getMeshletBufferHandle() const { return m_meshletBuffer.getBufferHandle(); }

		const OwnerRanges& getRangesForPoseSlot(PoseSlotId id) const { return m_slotRanges[id]; }
		//the last update wrote the meshlets of every slot again, with the bounds of the undeformed meshes
		bool haveSlotMeshletBoundsBeenReset() const { return m_slotMeshletBoundsReset; }

		//of what a render object shows, followed by the entries of the mesh's other submeshes
		RENDERER_MODULE_INTERFACE size_t getFirstEntryIndex(MeshIndex mesh, const RenderObjectPose& pose) const;

	private:
		//a mesh or a pose slot
		struct Owner
		{
			bool isSlot;
			size_t id;
		};

		void syncMeshStateToGPU();
		OwnerRanges& getRanges(const Owner& owner) { return owner.isSlot ? m_slotRanges[owner.id] : m_meshRanges[owner.id]; }
		void writeEntries(const Owner& owner, char* dst);
		void writeMeshlets(const Owner& owner, char* dst);
		void resizeRange(CoalescingRangeAllocator& allocator, Range& range, size_t count);
		//true when everything was written
		template<typename T>
		bool upload(DynamicSizeGpuBufferHelper<T>& buffer, const char* bufferName, const CoalescingRangeAllocator& allocator, Range OwnerRanges::* rangeOfOwner,
			const Owner* changedOwners, size_t changedOwnerCount, bool writeEverything, void (BindlessMeshManager::* writeOwner)(const Owner&, char*));

		CRenderer* m_renderer;
		DynamicSizeGpuBufferHelper<MeshEntryGPU> m_gpuBuffer;
		DynamicSizeGpuBufferHelper<MeshletDefinition> m_meshletBuffer;
		CoalescingRangeAllocator m_entryAllocator;
		CoalescingRangeAllocator m_meshletAllocator;
		Vector<OwnerRanges> m_meshRanges; //by mesh id
		Vector<OwnerRanges> m_slotRanges; //by pose slot id
		uint64_t m_syncedVersion = 0;
		uint64_t m_syncedSlotVersion = 0;
		bool m_slotMeshletBoundsReset = false;
	};
}