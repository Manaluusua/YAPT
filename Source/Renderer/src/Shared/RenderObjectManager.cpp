#include <Renderer/Shared/RenderObjectManager.h>
#include <Renderer/Shared/RenderObjectProxy.h>
#include <Renderer/Shared/MaterialProxy.h>
#include <Renderer/Shared/MeshProxy.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Renderer/Shared/MaterialInternal.h>
#include <Renderer/Shared/MeshManager.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/PoseSlotProxy.h>
#include <Renderer/Shared/SyncPointCheck.h>
#include <Common/CommonUtilities.h>
#include <Common/JobSystem.h>
#include <Common/Logger.h>
#include <array>
#include <numeric>

namespace YAPT
{
	MaterialPerSubmeshArray::MaterialPerSubmeshArray(MaterialInternal** matPtr, size_t materialCount)
	{
		m_materials.resize(materialCount);
		for (size_t i = 0; i < materialCount; ++i)
		{
			m_materials[i] = matPtr[i]->getID();
		}
	}

	MaterialPerSubmeshArray::MaterialPerSubmeshArray(MaterialInternal* material)
	{
		m_materials.push_back(material->getID());
	}

	const size_t RenderObjectManager::PEROBJECTDATA_GROW_COUNT = 256;

	RenderObjectManager::RenderObjectManager(GfxApiHandle gfx, MeshManager& meshMngr, MaterialManager& matMngr, const PoseSlotManager& poseSlotMngr)
		:m_gfx(gfx),
		m_meshMngr(meshMngr),
		m_matMngr(matMngr),
		m_poseSlotMngr(poseSlotMngr),
		m_layoutVersion(0),
		m_lastPoseVersion(0)
	{
		for (size_t i = 0; i < RENDEROBJECT_RENDERDATA_BUCKETS_COUNT; ++i)
		{
			m_freeRenderDataIndices[i] = true;
		}

	}
	RenderObjectManager::~RenderObjectManager()
	{
		
	}


	RenderObjectProxy* RenderObjectManager::createRenderObject()
	{
		YAPT_RENDERER_CALL_SUBMITTING_THREAD();
		RenderObjectProxy* ro = new RenderObjectProxy(this);
		ro->_renderObjectState = RenderObjectProxy::RENDEROBJECTSTATE_CREATED;
		m_changedRenderObjects.push_back(ro);
		return ro;
	}
	void RenderObjectManager::renderObjectReleased(RenderObjectProxy* obj)
	{
		YAPT_RENDERER_CALL_SUBMITTING_THREAD();
		addToChangedListIfNotAdded(obj);
		obj->_renderObjectState |= RenderObjectProxy::RENDEROBJECTSTATE_DESTROYED;
	}

	void RenderObjectManager::commitChanges()
	{
		m_createdEntries.clear();
		m_modifiedEntries.clear();
		m_modifiedReasons.clear();
		m_destroyedEntries.clear();

		Vector<RenderObjectProxy*> waiting;
		bool layoutChanged = false;
		bool poseSlotUsersChanged = false;

		for (size_t i = 0; i < m_changedRenderObjects.size(); ++i)
		{
			RenderObjectProxy* ro = m_changedRenderObjects[i];
			size_t state = ro->_renderObjectState;
			//check cornercase of being created and destroyed in the same frame
			if ((state & RenderObjectProxy::RENDEROBJECTSTATE_CREATED) != 0 && (state & RenderObjectProxy::RENDEROBJECTSTATE_DESTROYED) != 0)
			{
				delete ro;
				continue;
			}

			//meshes can complete later (e.g. async meshlet builds), and pose slots wait for their meshes. Keep the object pending until both are committed
			const bool destroyed = (state & RenderObjectProxy::RENDEROBJECTSTATE_DESTROYED) != 0;
			const bool needsMesh = (state & (RenderObjectProxy::RENDEROBJECTSTATE_CREATED | RenderObjectProxy::RENDEROBJECTSTATE_MESH_CHANGED)) != 0;
			const bool needsPoseSlot = (state & (RenderObjectProxy::RENDEROBJECTSTATE_CREATED | RenderObjectProxy::RENDEROBJECTSTATE_POSE_SLOT_CHANGED)) != 0;
			const MeshProxy* meshProxy = static_cast<const MeshProxy*>(ro->m_mesh.get());
			const PoseSlotProxy* poseSlotProxy = static_cast<const PoseSlotProxy*>(ro->m_poseSlot.get());
			const bool waitsForMesh = needsMesh && (meshProxy == nullptr || !meshProxy->isCommitted());
			const bool waitsForPoseSlot = needsPoseSlot && poseSlotProxy != nullptr && !poseSlotProxy->isCommitted();
			if (!destroyed && (waitsForMesh || waitsForPoseSlot))
			{
				waiting.push_back(ro);
				continue;
			}

			if ((state & RenderObjectProxy::RENDEROBJECTSTATE_CREATED) != 0)
			{
				ro->_id = createRenderObjectEntry(ro);
				m_createdEntries.push_back(ro->_id);
				layoutChanged = true;
				poseSlotUsersChanged |= getPoseForId(ro->_id).hasSlot();
			}
			else if ((state & RenderObjectProxy::RENDEROBJECTSTATE_MODIFIED) != 0 && !destroyed)
			{
				const bool hadPoseSlot = getPoseForId(ro->_id).hasSlot();
				replicateChanges(ro, ro->_id);
				m_modifiedEntries.push_back(ro->_id);
				m_modifiedReasons.push_back(uint32_t(state));
				layoutChanged |= (state & RenderObjectProxy::RENDEROBJECTSTATE_MESH_CHANGED) != 0;
				poseSlotUsersChanged |= getPoseForId(ro->_id).hasSlot() != hadPoseSlot;
			}

			if (destroyed)
			{
				m_destroyedEntries.push_back(ro->_id);
				layoutChanged = true;
				poseSlotUsersChanged |= getPoseForId(ro->_id).hasSlot();
				delete ro;
				ro = nullptr;
			}

			if (ro)
			{
				ro->_renderObjectState = RenderObjectProxy::RENDEROBJECTSTATE_NOCHANGES;
			}

		}

		//let go of the destroyed data (but remember the Id for one frame)
		for (auto entry : m_destroyedEntries)
		{
			m_renderObjects.removeEntry(entry);
		}

		std::swap(m_changedRenderObjects, waiting);
		m_version.commit(hasChanges());
		m_layoutVersion += layoutChanged ? 1 : 0;
		if (poseSlotUsersChanged)
		{
			findObjectsWithPoseSlot();
		}
	}

	void RenderObjectManager::findObjectsWithPoseSlot()
	{
		const RenderObjectPose* poses = getAllPoses();
		const RenderObjectId* ids = getAllIds();
		const size_t count = getNumberOfObjects();
		m_objectsWithPoseSlot.clear();
		for (size_t i = 0; i < count; ++i)
		{
			if (poses[i].hasSlot())
			{
				m_objectsWithPoseSlot.push_back(ids[i]);
			}
		}
	}

	void RenderObjectManager::renderObjectChanged(RenderObjectProxy* obj)
	{
		YAPT_RENDERER_CALL_SUBMITTING_THREAD();
		addToChangedListIfNotAdded(obj);
		obj->_renderObjectState |= RenderObjectProxy::RENDEROBJECTSTATE_MODIFIED;
	}
	void RenderObjectManager::addToChangedListIfNotAdded(RenderObjectProxy* obj)
	{
		if (obj->_renderObjectState == RenderObjectProxy::RENDEROBJECTSTATE_NOCHANGES)
		{
			m_changedRenderObjects.push_back(obj);
		}
	}

	void RenderObjectManager::fillMaterials(const Vector<RCObjectPtr<Material>>& src, MaterialPerSubmeshArray& dst)
	{
		dst.resize(src.size());

		for (size_t i = 0; i < src.size(); ++i)
		{
			dst[i] = static_cast<MaterialProxy*>(src[i].get())->getMaterialInternal()->getID();
		}
	}

	RenderObjectPose RenderObjectManager::findPose(const RenderObjectProxy& proxy) const
	{
		if (proxy.m_poseSlot.get() == nullptr) return {};

		const PoseSlotInternal& slot = m_poseSlotMngr.getPoseSlotInternal(static_cast<const PoseSlotProxy*>(proxy.m_poseSlot.get())->getID());
		const MeshIndex mesh = static_cast<MeshProxy*>(proxy.m_mesh.get())->getMeshInternal()->getID();
		size_t firstSubmesh = 0;
		for (size_t i = 0; i < slot.getMeshCount(); ++i)
		{
			if (slot.getMesh(i).mesh == mesh) return { uint32_t(slot.getID()), uint32_t(firstSubmesh) };
			firstSubmesh += m_meshMngr.getMeshInternal(slot.getMesh(i).mesh)->getSubmeshCount();
		}
		YAPT_LOG_ERROR("The mesh of a render object is not one of its pose slot's meshes, showing it undeformed");
		return {};
	}

	RenderObjectId RenderObjectManager::createRenderObjectEntry(RenderObjectProxy* proxy)
	{
		proxy->m_committedMesh = proxy->m_mesh;
		proxy->m_committedPoseSlot = proxy->m_poseSlot;
		proxy->m_committedMaterials = proxy->m_materials;

		mat4 t = proxy->m_transform;
		RenderData rData;
		rData.index = 0;

		MaterialPerSubmeshArray matArray;
		fillMaterials(proxy->m_materials, matArray);

		//this is a bit funny but have to create the entry first with dummy id (0) and after creation replace it with correct id
		RenderObjectId id = m_renderObjects.addEntry(
			0, 
			t,
			glm::inverse(t),
			AABB::createEmpty(),
			static_cast<MeshProxy*>(proxy->m_mesh.get())->getMeshInternal()->getID(),
			findPose(*proxy),
			matArray,
			proxy->m_flags,
			m_version.current + 1,
			rData, rData, rData, rData, rData, rData
		);
		m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Id>(id) = id;
		return id;
	}
	void RenderObjectManager::replicateChanges(RenderObjectProxy* src, size_t dstIndex)
	{
		m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::ChangeVersion>(dstIndex) = m_version.current + 1;

		if ((src->_renderObjectState & RenderObjectProxy::RENDEROBJECTSTATE_MATERIAL_CHANGED) != 0)
		{
			MaterialPerSubmeshArray matArray;
			fillMaterials(src->m_materials, matArray);

			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Material>(dstIndex) = matArray;
			src->m_committedMaterials = src->m_materials;
		}

		if ((src->_renderObjectState & RenderObjectProxy::RENDEROBJECTSTATE_MESH_CHANGED) != 0)
		{
			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Mesh>(dstIndex) = static_cast<MeshProxy*>(src->m_mesh.get())->getMeshInternal()->getID();
			src->m_committedMesh = src->m_mesh;
		}

		if ((src->_renderObjectState & (RenderObjectProxy::RENDEROBJECTSTATE_MESH_CHANGED | RenderObjectProxy::RENDEROBJECTSTATE_POSE_SLOT_CHANGED)) != 0)
		{
			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Pose>(dstIndex) = findPose(*src);
			src->m_committedPoseSlot = src->m_poseSlot;
		}

		if ((src->_renderObjectState & RenderObjectProxy::RENDEROBJECTSTATE_TRANSFORM_CHANGED) != 0)
		{
			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Transform>(dstIndex) = src->m_transform;
		}

		if ((src->_renderObjectState & RenderObjectProxy::RENDEROBJECTSTATE_FLAGS_CHANGED) != 0)
		{
			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Flags>(dstIndex) = src->m_flags;
		}
	}

	mat4& RenderObjectManager::getWorldMatrixForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Transform>(id);
	}
	mat4& RenderObjectManager::getWorldInverseMatrixForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Transform_Inverse>(id);
	}
	MeshIndex RenderObjectManager::getMeshForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Mesh>(id);
	}
	const RenderObjectPose& RenderObjectManager::getPoseForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Pose>(id);
	}
	MaterialPerSubmeshArray& RenderObjectManager::getMaterialForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Material>(id);
	}

	AABB& RenderObjectManager::getBoundsForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Bounds>(id);
	}

	uint32_t RenderObjectManager::getFlagsForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Flags>(id);
	}

	RenderObjectManager::RenderData* RenderObjectManager::getRenderDataForId(RenderObjectId id, size_t renderDataIndex)
	{
		assert(isValidRenderDataIndex(renderDataIndex));
		switch (renderDataIndex)
		{
		case 0:
			return &m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::RenderData0>(id);
			break;
		case 1:
			return &m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::RenderData1>(id);
			break;
		case 2:
			return &m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::RenderData2>(id);
			break;
		case 3:
			return &m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::RenderData3>(id);
			break;
		case 4:
			return &m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::RenderData4>(id);
			break;
		case 5:
			return &m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::RenderData5>(id);
			break;
		default:
			return nullptr;
		}
	}

	size_t RenderObjectManager::getNumberOfObjects()
	{
		return m_renderObjects.getDataCount();
	}
	mat4* RenderObjectManager::getAllWorldMatrices()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Transform>();
	}
	mat4* RenderObjectManager::getAllWorldInverseMatrices()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Transform_Inverse>();
	}
	MeshIndex* RenderObjectManager::getAllMeshes()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Mesh>();
	}
	const RenderObjectPose* RenderObjectManager::getAllPoses()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Pose>();
	}
	MaterialPerSubmeshArray* RenderObjectManager::getAllMaterials()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Material>();
	}

	AABB* RenderObjectManager::getAllBounds()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Bounds>();
	}

	const uint32_t* RenderObjectManager::getAllFlags()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Flags>();
	}

	const uint64_t* RenderObjectManager::getAllChangeVersions()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::ChangeVersion>();
	}

	const RenderObjectId* RenderObjectManager::getAllIds()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Id>();
	}

	RenderObjectManager::RenderData* RenderObjectManager::getAllRenderData(size_t renderDataIndex)
	{
		assert(isValidRenderDataIndex(renderDataIndex));
		switch (renderDataIndex)
		{
		case 0:
			return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::RenderData0>();
			break;
		case 1:
			return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::RenderData1>();
			break;
		case 2:
			return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::RenderData2>();
			break;
		case 3:
			return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::RenderData3>();
			break;
		case 4:
			return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::RenderData4>();
			break;
		case 5:
			return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::RenderData5>();
			break;
		default:
			return nullptr;
		}
	}

	size_t RenderObjectManager::acquireRenderDataIndex()
	{
		size_t val = INVALID_RENDERDATA_INDEX;
		for (size_t i = 0; i < RENDEROBJECT_RENDERDATA_BUCKETS_COUNT; ++i)
		{
			if (m_freeRenderDataIndices[i])
			{
				m_freeRenderDataIndices[i] = false;
				val = i;
				break;
			}
		}
		assert(isValidRenderDataIndex(val));
		return val;
	}
	void RenderObjectManager::freeRenderDataIndex(size_t index)
	{
		assert(isValidRenderDataIndex(index));
		m_freeRenderDataIndices[index] = true;
	}

	void RenderObjectManager::findOutdatedObjects()
	{
		const uint64_t lastPoseVersion = m_lastPoseVersion;
		m_lastPoseVersion = m_poseSlotMngr.getPoseVersion();
		m_outdatedObjects.clear();

		const MeshIndex* modifiedMeshes;
		size_t modifiedMeshCount;
		m_meshMngr.getModifiedEntries(modifiedMeshes, modifiedMeshCount);
		if (modifiedMeshCount > 0)
		{
			m_outdatedObjects.resize(getNumberOfObjects());
			std::iota(m_outdatedObjects.begin(), m_outdatedObjects.end(), size_t(0));
			return;
		}

		for (const Vector<RenderObjectId>* changed : { &m_createdEntries, &m_modifiedEntries })
		{
			for (RenderObjectId id : *changed)
			{
				m_outdatedObjects.push_back(getDataIndexForRenderObjectId(id));
			}
		}

		if (m_lastPoseVersion == lastPoseVersion) return;
		const RenderObjectPose* poses = getAllPoses();
		const uint64_t* changeVersions = getAllChangeVersions();
		for (RenderObjectId id : m_objectsWithPoseSlot)
		{
			const size_t index = getDataIndexForRenderObjectId(id);
			const bool alreadyAdded = hasChanges() && changeVersions[index] == m_version.current;
			if (!alreadyAdded && m_poseSlotMngr.getPoseVersionForId(poses[index].slot) > lastPoseVersion)
			{
				m_outdatedObjects.push_back(index);
			}
		}
	}

	JobHandle RenderObjectManager::issueTransformAndBoundsUpdateJobs(JobSystem& pool)
	{
		findOutdatedObjects();
		constexpr size_t MAX_JOBS = 16;
		constexpr size_t MIN_ITEMS_PER_JOB = 100;
		YAPT::mat4* wMat = getAllWorldMatrices();
		YAPT::mat4* wMatInverse = getAllWorldInverseMatrices();
		MeshIndex* meshes = getAllMeshes();
		const RenderObjectPose* poses = getAllPoses();
		AABB* bounds = getAllBounds();
		size_t count = m_outdatedObjects.size();
		size_t numberOfJobs = max(size_t(1), min(size_t(MAX_JOBS), count / MIN_ITEMS_PER_JOB));
		size_t operationsPerJob = (count + numberOfJobs - 1) / numberOfJobs;

		std::array<JobHandle, MAX_JOBS> deps;

		if (count == 0)
		{
			return JobHandle{};
		}

		m_updateBoundsJobItems.resize(numberOfJobs);

		auto updateBoundsFunc = [](void* usrData)
		{
			UpdateBoundsItem* item = static_cast<UpdateBoundsItem*>(usrData);
			for (size_t i = 0; i < item->entryCount; ++i)
			{
				size_t index = item->dataIndices[i];
				const RenderObjectPose& pose = item->poses[index];
				const mat4& t = item->transforms[index];

				const AABB& localBounds = pose.hasSlot() ? item->poseSlotMngr->getPoseSlotInternal(pose.slot).getBounds() : item->meshMngr->getMeshInternal(item->meshes[index])->getBounds();

				AABB transformedBounds = AABB::createEmpty();

				for (size_t c = 0; c < 8; ++c)
				{
					float x = (c % 2) == 0 ? localBounds.min.x : localBounds.max.x;
					float y = ((c / 2) % 2) == 0 ? localBounds.min.y : localBounds.max.y;
					float z = c < 4 ? localBounds.min.z : localBounds.max.z;

					transformedBounds.encapsulate(t * glm::vec4(x, y, z, 1.f));
				}

				item->bounds[index] = transformedBounds;
				item->transformsInv[index] = glm::inverse(t);
			}

		};

		size_t offset = 0;
		for (size_t i = 0; i < numberOfJobs; ++i)
		{
			UpdateBoundsItem& item = m_updateBoundsJobItems[i];
			item.meshMngr = &m_meshMngr;
			item.poseSlotMngr = &m_poseSlotMngr;
			item.bounds = bounds;
			item.meshes = meshes;
			item.poses = poses;
			item.transforms = wMat;
			item.transformsInv = wMatInverse;
			item.dataIndices = m_outdatedObjects.data() + offset;
			item.entryCount = min(operationsPerJob, count - offset);
			offset += item.entryCount;
		}


		for (size_t i = 0; i < numberOfJobs; ++i)
		{
			JobHandle h = pool.submit(updateBoundsFunc, &m_updateBoundsJobItems[i]);
			deps[i] = h;
		}

		return pool.combineDependencies(deps.data(), numberOfJobs);
	}

	void RenderObjectManager::getCreatedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const
	{
		ids = m_createdEntries.data();
		numberOfEntries = m_createdEntries.size();
	}

	void RenderObjectManager::getDestroyedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const
	{
		ids = m_destroyedEntries.data();
		numberOfEntries = m_destroyedEntries.size();
	}

	void RenderObjectManager::getModifiedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const
	{
		ids = m_modifiedEntries.data();
		numberOfEntries = m_modifiedEntries.size();
	}

	const uint32_t* RenderObjectManager::getModifiedReasons() const
	{
		return m_modifiedReasons.data();
	}

	size_t RenderObjectManager::getDataIndexForRenderObjectId(RenderObjectId id) const
	{
		return m_renderObjects.getDataIndex(id);
	}

	RenderObjectId RenderObjectManager::getHighestId()
	{
		return m_renderObjects.getHighestAllocatedId();
	}

	bool RenderObjectManager::hasChanges() const
	{
		return m_modifiedEntries.size() > 0 || m_destroyedEntries.size() > 0 || m_createdEntries.size() > 0;
	}

	uint64_t RenderObjectManager::getVersion() const
	{
		return m_version.current;
	}

	uint64_t RenderObjectManager::getDeltaBaseVersion() const
	{
		return m_version.deltaBase;
	}

	uint64_t RenderObjectManager::getLayoutVersion() const
	{
		return m_layoutVersion;
	}
}
