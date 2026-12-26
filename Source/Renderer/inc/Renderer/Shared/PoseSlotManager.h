#pragma once

#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/ChangeVersion.h>
#include <Renderer/Shared/PoseSlotInternal.h>
#include <Common/BubbleArray.h>
#include <Common/GrowingMultiProducerPendingList.h>
#include <vector>

namespace YAPT
{
	class CRenderer;
	class Mesh;
	class PoseSlotProxy;
	class SkinnedVertexMemory;

	class PoseSlotManager
	{
		friend class PoseSlotProxy;
	public:
		typedef BubbleArray<PoseSlotInternal>::ConstIterator ConstPoseSlotIterator;

		explicit PoseSlotManager(CRenderer* renderer);
		~PoseSlotManager();

		//nullptr when the meshes can't be skinned
		PoseSlotProxy* createPoseSlot(Mesh* const* meshes, size_t meshCount, size_t jointCount);

		//after the meshes
		void commitChanges();
		//in render ahead of the commits, which must not release buffers whose descriptors are still being written
		void releaseUnusedMemory();

		RENDERER_MODULE_INTERFACE const PoseSlotInternal& getPoseSlotInternal(PoseSlotId id) const;
		ConstPoseSlotIterator getPoseSlotIterator() const { return m_slots.getConstIterator(); }
		RENDERER_MODULE_INTERFACE size_t getHighestAllocatedIndex() const;
		RENDERER_MODULE_INTERFACE size_t getActiveEntriesCount() const;

		//the set of slots: a slot is modified when one of its meshes was. A new pose is not a change here
		RENDERER_MODULE_INTERFACE void getCreatedEntries(const PoseSlotId*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getModifiedEntries(const PoseSlotId*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getDestroyedEntries(const PoseSlotId*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE uint64_t getVersion() const;
		//version the created/modified/destroyed lists apply on top of
		RENDERER_MODULE_INTERFACE uint64_t getDeltaBaseVersion() const;

		//bumped on every commit that skins slots again
		RENDERER_MODULE_INTERFACE uint64_t getPoseVersion() const;
		//the pose version of the last commit that skinned this slot. A reused id never repeats an older value
		RENDERER_MODULE_INTERFACE uint64_t getPoseVersionForId(PoseSlotId id) const;

		//created, modified or a new pose in the last commit. Only for the skinning pass, which runs after every commit
		const std::vector<PoseSlotId>& getUpdatedEntries() const { return m_updatedEntries; }
		const SkinnedVertexMemory& getVertexMemory() const { return *m_vertexMemory; }

	private:
		void poseChanged(PoseSlotProxy* obj);
		void poseSlotReleased(PoseSlotProxy* obj);
		void addToChangedListIfNotAdded(PoseSlotProxy* obj);

		bool meshesAreCommitted(const PoseSlotProxy& obj) const;
		void findSlotsOfModifiedMeshes();
		AABB getBoundsOfMeshes(const PoseSlotInternal& slot) const;

		CRenderer* m_renderer;
		SkinnedVertexMemory* m_vertexMemory;

		std::vector<PoseSlotId> m_createdEntries;
		std::vector<PoseSlotId> m_modifiedEntries;
		std::vector<PoseSlotId> m_destroyedEntries;
		std::vector<PoseSlotId> m_updatedEntries;

		BubbleArray<PoseSlotInternal> m_slots;

		GrowingMultiProducerPendingList<PoseSlotProxy*> m_changedSlots;
		std::vector<PoseSlotProxy*> m_slotsWaitingForMeshes;

		ChangeVersion m_version;
		uint64_t m_poseVersion;
	};
}
