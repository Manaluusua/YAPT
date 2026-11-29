#pragma once
#include <vector>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/ChangeVersion.h>

#include <Renderer/Mesh.h>
#include <Common/BubbleArray.h>
#include <Common/GrowingMultiProducerPendingList.h>
#include <Renderer/Buffer.h>
#include <Common/RCObjectPtr.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Gfx/GfxApi.h>
#include <xxhash.h>

namespace YAPT
{
	

	class MeshProxy;
	
	class MeshManager
	{
		friend class MeshProxy;
	public:
		typedef BubbleArray<MeshInternal>::Iterator MeshIterator;
		typedef BubbleArray<MeshInternal>::ConstIterator ConstMeshIterator;
		
		MeshManager(GfxApiHandle gfx);
		~MeshManager();

		MeshProxy* createMesh(const VertexBufferLayout* layouts, size_t numberOfVertexBufferLayouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices);
		void meshReleased(MeshProxy* obj);

		void commitChanges();

		RENDERER_MODULE_INTERFACE MeshInternal* getMeshInternal(MeshIndex id);

		RENDERER_MODULE_INTERFACE void getCreatedEntries(const MeshIndex*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getDestroyedEntries(const MeshIndex*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getModifiedEntries(const MeshIndex*& ids, size_t& numberOfEntries) const;

		MeshIterator getMeshIterator() { return m_meshes.getIterator(); }
		ConstMeshIterator getMeshIterator() const { return m_meshes.getConstIterator(); }
		RENDERER_MODULE_INTERFACE size_t getHighestAllocatedIndex() const;
		RENDERER_MODULE_INTERFACE size_t getActiveEntriesCount() const;

		bool hasChanges() const;
		//bumped on every commit that has created, modified or destroyed entries
		RENDERER_MODULE_INTERFACE uint64_t getVersion() const;
		//version the created/modified/destroyed lists apply on top of
		RENDERER_MODULE_INTERFACE uint64_t getDeltaBaseVersion() const;

		RENDERER_MODULE_INTERFACE size_t getTotalSubmeshCount() const;

	private:
		void meshChanged(MeshProxy* obj);
		void addToChangedListIfNotAdded(MeshProxy* obj);
		
		MeshLayoutID getMeshLayoutIDForLayout(const MeshLayoutInfo& id);

		MeshIndex createMeshEntry(MeshProxy* obj);
		void replicateChanges(MeshProxy* src, MeshInternal& dst);
		void destroyMeshEntry(MeshProxy* obj);

		GfxApiHandle m_gfx;

		std::vector<MeshIndex> m_createdEntries;
		std::vector<MeshIndex> m_modifiedEntries;
		std::vector<MeshIndex> m_destroyedEntries;

		BubbleArray<MeshInternal> m_meshes;

		GrowingMultiProducerPendingList<MeshProxy*> m_changedMeshes;

		XXH64_state_t* m_hashState;
		size_t m_totalSubmeshCount;
		ChangeVersion m_version;
	};
}
