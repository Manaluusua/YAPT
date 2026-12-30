#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/MeshProxy.h>
#include <Renderer/Shared/PoseSlotProxy.h>
#include <Renderer/Shared/SkinnedVertexMemory.h>
#include <Renderer/Shared/SyncPointCheck.h>
#include <Common/Logger.h>
#include <algorithm>
#include <utility>

namespace YAPT
{
	static constexpr uint32_t POSITION_SIZE_IN_DWORDS = 3;
	static constexpr uint32_t NORMAL_SIZE_IN_DWORDS = 3;
	static constexpr uint32_t TANGENT_SIZE_IN_DWORDS = 4;

	static bool hasFormat(const MeshLayoutInfo& info, const AttributeMapping& mapping, ResourceFormat format)
	{
		return mapping.isValid() && info.vertexBufferConfigurations[mapping.bufferIndex].attributes[mapping.attributeIndex].format == format;
	}

	static bool isInfluenceAttribute(const MeshLayoutInfo& info, const AttributeMapping& mapping, uint32_t bufferIndex, ResourceFormat format, uint32_t offset)
	{
		return hasFormat(info, mapping, format) && mapping.bufferIndex == bufferIndex && info.vertexBufferConfigurations[bufferIndex].offsetFromVertexStart[mapping.attributeIndex] == offset;
	}

	//what skinVertices.comp reads
	static const char* findLayoutProblem(const MeshLayoutInfo& info)
	{
		if (info.numberOfVertices == 0) return "it has no vertices";
		if (!info.joints0.isValid() || !info.weights0.isValid()) return "it has no joints and weights";
		if (!hasFormat(info, info.position0, ResourceFormat::RGB32_SFLOAT)) return "its positions are not RGB32_SFLOAT";
		if (info.normal0.isValid() && !hasFormat(info, info.normal0, ResourceFormat::RGB32_SFLOAT)) return "its normals are not RGB32_SFLOAT";
		if (info.tangent0.isValid() && !hasFormat(info, info.tangent0, ResourceFormat::RGBA32_SFLOAT)) return "its tangents are not RGBA32_SFLOAT";

		uint32_t buffer = info.joints0.bufferIndex;
		bool eightInfluences = info.joints1.isValid() || info.weights1.isValid();
		bool valid = isInfluenceAttribute(info, info.joints0, buffer, ResourceFormat::RGBA16_UINT, 0) &&
			isInfluenceAttribute(info, info.weights0, buffer, ResourceFormat::RGBA16_UNORM, 8) &&
			info.vertexBufferConfigurations[buffer].stride == (eightInfluences ? 32u : 16u);
		if (eightInfluences)
		{
			valid = valid && isInfluenceAttribute(info, info.joints1, buffer, ResourceFormat::RGBA16_UINT, 16) &&
				isInfluenceAttribute(info, info.weights1, buffer, ResourceFormat::RGBA16_UNORM, 24);
		}
		return valid ? nullptr : "its joints (RGBA16_UINT) and weights (RGBA16_UNORM) are not interleaved in a buffer of their own";
	}

	PoseSlotManager::PoseSlotManager(CRenderer* renderer)
		:m_renderer(renderer),
		m_vertexMemory(new SkinnedVertexMemory(renderer)),
		m_changedSlots(256),
		m_poseVersion(0)
	{

	}

	PoseSlotManager::~PoseSlotManager()
	{
		delete m_vertexMemory;
	}

	PoseSlotProxy* PoseSlotManager::createPoseSlot(Mesh* const* meshes, size_t meshCount, size_t jointCount)
	{
		if (meshCount == 0 || jointCount == 0)
		{
			YAPT_LOG_ERROR("A pose slot needs at least one mesh and one joint");
			return nullptr;
		}

		Vector<PoseSlotMesh> streams(meshCount);
		size_t dwordCount = 0;
		auto addStream = [&dwordCount](bool exists, size_t sizeInDwords)
		{
			if (!exists) return PoseSlotMesh::NO_STREAM;
			uint32_t offset = uint32_t(dwordCount);
			dwordCount += sizeInDwords;
			return offset;
		};
		for (size_t i = 0; i < meshCount; ++i)
		{
			const MeshLayoutInfo& info = static_cast<const MeshProxy*>(meshes[i])->getMeshLayoutInfo();
			const char* problem = std::find(meshes, meshes + i, meshes[i]) != meshes + i ? "it is listed twice" : findLayoutProblem(info);
			if (problem != nullptr)
			{
				YAPT_LOG_ERROR("Can't create a pose slot, mesh %zu can't be skinned: %s", i, problem);
				return nullptr;
			}
			streams[i].mesh = InvalidMeshIndex;
			streams[i].vertexCount = uint32_t(info.numberOfVertices);
			streams[i].positionOffset = addStream(true, info.numberOfVertices * POSITION_SIZE_IN_DWORDS);
			streams[i].previousPositionOffset = addStream(true, info.numberOfVertices * POSITION_SIZE_IN_DWORDS);
			streams[i].normalOffset = addStream(info.normal0.isValid(), info.numberOfVertices * NORMAL_SIZE_IN_DWORDS);
			streams[i].tangentOffset = addStream(info.tangent0.isValid(), info.numberOfVertices * TANGENT_SIZE_IN_DWORDS);
		}

		SkinnedVertexRange vertices;
		if (!m_vertexMemory->allocate(dwordCount, vertices)) return nullptr;
		for (PoseSlotMesh& mesh : streams)
		{
			for (uint32_t* offset : { &mesh.positionOffset, &mesh.previousPositionOffset, &mesh.normalOffset, &mesh.tangentOffset })
			{
				*offset += *offset != PoseSlotMesh::NO_STREAM ? vertices.offset : 0;
			}
		}

		PoseSlotProxy* slot = new PoseSlotProxy(this, meshes, streams, jointCount, vertices);
		slot->_state = PoseSlotProxy::POSESLOTSTATE_CREATED;
		*m_changedSlots.add(1) = slot;
		return slot;
	}

	void PoseSlotManager::poseChanged(PoseSlotProxy* obj)
	{
		addToChangedListIfNotAdded(obj);
		obj->_state |= PoseSlotProxy::POSESLOTSTATE_POSE_CHANGED;
	}

	void PoseSlotManager::poseSlotReleased(PoseSlotProxy* obj)
	{
		YAPT_RENDERER_CALL();
		addToChangedListIfNotAdded(obj);
		obj->_state |= PoseSlotProxy::POSESLOTSTATE_DESTROYED;
	}

	void PoseSlotManager::addToChangedListIfNotAdded(PoseSlotProxy* obj)
	{
		if (obj->_state == PoseSlotProxy::POSESLOTSTATE_NOCHANGES)
		{
			*m_changedSlots.add(1) = obj;
		}
	}

	bool PoseSlotManager::meshesAreCommitted(const PoseSlotProxy& obj) const
	{
		return std::all_of(obj.m_meshes.begin(), obj.m_meshes.end(), [](const RCPtr<Mesh>& mesh) { return static_cast<const MeshProxy*>(mesh.get())->isCommitted(); });
	}

	void PoseSlotManager::commitChanges()
	{
		m_createdEntries.clear();
		m_modifiedEntries.clear();
		m_destroyedEntries.clear();
		m_updatedEntries.clear();

		Vector<PoseSlotProxy*> changed(std::move(m_slotsWaitingForMeshes));
		for (PoseSlotProxy* slot : m_changedSlots.getAll())
		{
			changed.push_back(slot);
		}
		m_changedSlots.clear();

		for (PoseSlotProxy* slot : changed)
		{
			const bool created = (slot->_state & PoseSlotProxy::POSESLOTSTATE_CREATED) != 0;
			if ((slot->_state & PoseSlotProxy::POSESLOTSTATE_DESTROYED) != 0)
			{
				m_vertexMemory->free(slot->_vertices);
				if (!created)
				{
					m_destroyedEntries.push_back(slot->_id);
				}
				delete slot;
				continue;
			}
			if (created)
			{
				if (!meshesAreCommitted(*slot))
				{
					m_slotsWaitingForMeshes.push_back(slot);
					continue;
				}
				for (size_t i = 0; i < slot->m_meshes.size(); ++i)
				{
					slot->_streams[i].mesh = static_cast<MeshProxy*>(slot->m_meshes[i].get())->getMeshInternal()->getID();
				}
				slot->_id = m_slots.addEntry(slot->_vertices, slot->_streams);
				m_slots.getDataEntryWithId(slot->_id).m_jointMatrices.resize(slot->m_jointCount);
				m_createdEntries.push_back(slot->_id);
			}

			PoseSlotInternal& committed = m_slots.getDataEntryWithId(slot->_id);
			std::swap(committed.m_jointMatrices, slot->m_jointMatrices);
			committed.m_usesMeshBounds = slot->m_usesMeshBounds;
			committed.m_bounds = slot->m_usesMeshBounds ? getBoundsOfMeshes(committed) : slot->m_bounds;
			m_updatedEntries.push_back(slot->_id);
			slot->_state = PoseSlotProxy::POSESLOTSTATE_NOCHANGES;
		}

		for (PoseSlotId id : m_destroyedEntries)
		{
			m_slots.removeEntry(id);
		}
		findSlotsOfModifiedMeshes();

		if (!m_updatedEntries.empty())
		{
			++m_poseVersion;
		}
		for (PoseSlotId id : m_updatedEntries)
		{
			PoseSlotInternal& slot = m_slots.getDataEntryWithId(id);
			slot.m_isFirstSkinning = slot.m_poseVersion == 0;
			slot.m_poseVersion = m_poseVersion;
			slot.m_skinnedFrame = uint32_t(m_renderer->getFrameIndex());
		}

		m_vertexMemory->commitPages();
		m_version.commit(!m_createdEntries.empty() || !m_modifiedEntries.empty() || !m_destroyedEntries.empty());
	}

	void PoseSlotManager::findSlotsOfModifiedMeshes()
	{
		const MeshManager& meshes = m_renderer->getMeshManager();
		const MeshIndex* modifiedMeshes;
		size_t modifiedMeshCount;
		meshes.getModifiedEntries(modifiedMeshes, modifiedMeshCount);
		if (modifiedMeshCount == 0 || m_slots.getNumberOfActiveEntries() == 0) return;

		Vector<bool> isModified(meshes.getHighestAllocatedIndex() + 1, false);
		for (size_t i = 0; i < modifiedMeshCount; ++i)
		{
			isModified[modifiedMeshes[i]] = true;
		}
		Vector<bool> isCreated(m_slots.getHighestIndexAllocated() + 1, false);
		for (PoseSlotId id : m_createdEntries)
		{
			isCreated[id] = true;
		}
		Vector<bool> isUpdated(m_slots.getHighestIndexAllocated() + 1, false);
		for (PoseSlotId id : m_updatedEntries)
		{
			isUpdated[id] = true;
		}

		auto iter = m_slots.getIterator();
		for (PoseSlotInternal* slot = iter.getCurrent(); slot != nullptr; slot = iter.getNextValidEntry())
		{
			if (isCreated[slot->m_id] || std::none_of(slot->m_meshes.begin(), slot->m_meshes.end(), [&](const PoseSlotMesh& mesh) { return isModified[mesh.mesh]; })) continue;

			m_modifiedEntries.push_back(slot->m_id);
			if (slot->m_usesMeshBounds)
			{
				slot->m_bounds = getBoundsOfMeshes(*slot);
			}
			if (!isUpdated[slot->m_id])
			{
				m_updatedEntries.push_back(slot->m_id);
			}
		}
	}

	AABB PoseSlotManager::getBoundsOfMeshes(const PoseSlotInternal& slot) const
	{
		AABB bounds = AABB::createEmpty();
		for (const PoseSlotMesh& mesh : slot.m_meshes)
		{
			bounds.encapsulate(m_renderer->getMeshManager().getMeshInternal(mesh.mesh)->getBounds());
		}
		return bounds;
	}

	void PoseSlotManager::releaseUnusedMemory()
	{
		m_vertexMemory->releaseEmptyPages();
	}

	const PoseSlotInternal& PoseSlotManager::getPoseSlotInternal(PoseSlotId id) const
	{
		return m_slots.getDataEntryWithId(id);
	}

	size_t PoseSlotManager::getHighestAllocatedIndex() const
	{
		return m_slots.getHighestIndexAllocated();
	}

	size_t PoseSlotManager::getActiveEntriesCount() const
	{
		return m_slots.getNumberOfActiveEntries();
	}

	void PoseSlotManager::getCreatedEntries(const PoseSlotId*& ids, size_t& numberOfEntries) const
	{
		ids = m_createdEntries.data();
		numberOfEntries = m_createdEntries.size();
	}

	void PoseSlotManager::getModifiedEntries(const PoseSlotId*& ids, size_t& numberOfEntries) const
	{
		ids = m_modifiedEntries.data();
		numberOfEntries = m_modifiedEntries.size();
	}

	void PoseSlotManager::getDestroyedEntries(const PoseSlotId*& ids, size_t& numberOfEntries) const
	{
		ids = m_destroyedEntries.data();
		numberOfEntries = m_destroyedEntries.size();
	}

	uint64_t PoseSlotManager::getVersion() const
	{
		return m_version.current;
	}

	uint64_t PoseSlotManager::getDeltaBaseVersion() const
	{
		return m_version.deltaBase;
	}

	uint64_t PoseSlotManager::getPoseVersion() const
	{
		return m_poseVersion;
	}

	uint64_t PoseSlotManager::getPoseVersionForId(PoseSlotId id) const
	{
		return getPoseSlotInternal(id).getPoseVersion();
	}
}
