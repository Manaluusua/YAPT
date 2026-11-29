#include <Renderer/Shared/RenderObjectManager.h>
#include <Renderer/Shared/RenderObjectProxy.h>
#include <Renderer/Shared/MaterialProxy.h>
#include <Renderer/Shared/MeshProxy.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Renderer/Shared/MaterialInternal.h>
#include <Renderer/Shared/MeshManager.h>
#include <Common/CommonUtilities.h>
#include <Common/JobSystem.h>
#include <array>

namespace YAPT
{
	MaterialPerSubmeshArray::MaterialPerSubmeshArray()
		:m_data(nullptr),
		m_count(0)
	{
	}

	MaterialPerSubmeshArray::MaterialPerSubmeshArray(MaterialInternal** matPtr, size_t materialCount)
		:MaterialPerSubmeshArray()
	{
		resize(materialCount);
		for (size_t i = 0; i < materialCount; ++i)
		{
			m_data[i] = matPtr[i]->getID();
		}
	}

	MaterialPerSubmeshArray::MaterialPerSubmeshArray(MaterialInternal* material)
		:MaterialPerSubmeshArray()
	{
		resize(1);
		m_data[0] = material->getID();
	}

	MaterialPerSubmeshArray::~MaterialPerSubmeshArray()
	{
		delete[] m_data;
	}

	MaterialPerSubmeshArray::MaterialPerSubmeshArray(const MaterialPerSubmeshArray& other)
		:MaterialPerSubmeshArray()
	{
		*this = other;
	}

	MaterialPerSubmeshArray& MaterialPerSubmeshArray::operator=(const MaterialPerSubmeshArray& other)
	{
		if (this != &other)
		{
			resize(other.m_count);
			for (size_t i = 0; i < m_count; ++i)
			{
				m_data[i] = other.m_data[i];
			}
		}
		return *this;
	}

	MaterialPerSubmeshArray::MaterialPerSubmeshArray(MaterialPerSubmeshArray&& other) noexcept
		:m_data(other.m_data),
		m_count(other.m_count)
	{
		other.m_data = nullptr;
		other.m_count = 0;
	}

	MaterialPerSubmeshArray& MaterialPerSubmeshArray::operator=(MaterialPerSubmeshArray&& other) noexcept
	{
		if (this != &other)
		{
			delete[] m_data;
			m_data = other.m_data;
			m_count = other.m_count;
			other.m_data = nullptr;
			other.m_count = 0;
		}
		return *this;
	}

	void MaterialPerSubmeshArray::resize(size_t count)
	{
		if (count == m_count)
		{
			return;
		}

		MaterialIndex* data = count > 0 ? new MaterialIndex[count] : nullptr;
		for (size_t i = 0; i < count; ++i)
		{
			data[i] = i < m_count ? m_data[i] : InvalidMaterialId;
		}
		delete[] m_data;
		m_data = data;
		m_count = count;
	}

	const size_t RenderObjectManager::PEROBJECTDATA_GROW_COUNT = 256;

	RenderObjectManager::RenderObjectManager(GfxApiHandle gfx, MeshManager& meshMngr, MaterialManager& matMngr)
		:m_gfx(gfx),
		m_meshMngr(meshMngr),
		m_matMngr(matMngr)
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
		RenderObjectProxy* ro = new RenderObjectProxy(this);
		ro->_renderObjectState = RenderObjectProxy::RENDEROBJECTSTATE_CREATED;
		m_changedRenderObjects.push_back(ro);
		return ro;
	}
	void RenderObjectManager::renderObjectReleased(RenderObjectProxy* obj)
	{
		addToChangedListIfNotAdded(obj);
		obj->_renderObjectState |= RenderObjectProxy::RENDEROBJECTSTATE_DESTROYED;
	}

	void RenderObjectManager::commitChanges()
	{
		m_createdEntries.clear();
		m_modifiedEntries.clear();
		m_destroyedEntries.clear();

		std::vector<RenderObjectProxy*> waitingForMesh;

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

			//meshes can complete later (e.g. async meshlet builds), keep the object pending until its mesh is committed
			const bool needsMesh = (state & RenderObjectProxy::RENDEROBJECTSTATE_CREATED) != 0 || (state & RenderObjectProxy::RENDEROBJECTSTATE_MESH_CHANGED) != 0;
			const MeshProxy* meshProxy = static_cast<const MeshProxy*>(ro->m_mesh.get());
			if (needsMesh && (state & RenderObjectProxy::RENDEROBJECTSTATE_DESTROYED) == 0 && (meshProxy == nullptr || !meshProxy->isCommitted()))
			{
				waitingForMesh.push_back(ro);
				continue;
			}

			if ((state & RenderObjectProxy::RENDEROBJECTSTATE_CREATED) != 0)
			{
				ro->_id = createRenderObjectEntry(ro);
				m_createdEntries.push_back(ro->_id);
			}
			else if ((state & RenderObjectProxy::RENDEROBJECTSTATE_MODIFIED) != 0)
			{
				replicateChanges(ro, ro->_id);
				m_modifiedEntries.push_back(ro->_id);
			}



			if ((state & RenderObjectProxy::RENDEROBJECTSTATE_DESTROYED) != 0)
			{
				m_destroyedEntries.push_back(ro->_id);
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

		m_changedRenderObjects.swap(waitingForMesh);
		m_version.commit(hasChanges());
	}

	void RenderObjectManager::renderObjectChanged(RenderObjectProxy* obj)
	{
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

	void RenderObjectManager::fillMaterials(const std::vector<RCObjectPtr<Material>>& src, MaterialPerSubmeshArray& dst)
	{
		dst.resize(src.size());

		for (size_t i = 0; i < src.size(); ++i)
		{
			dst[i] = static_cast<MaterialProxy*>(src[i].get())->getMaterialInternal()->getID();
		}
	}

	RenderObjectId RenderObjectManager::createRenderObjectEntry(const RenderObjectProxy* proxy)
	{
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
			matArray,
			rData, rData, rData, rData, rData, rData
		);
		m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Id>(id) = id;
		return id;
	}
	void RenderObjectManager::replicateChanges(RenderObjectProxy* src, size_t dstIndex)
	{
		if ((src->_renderObjectState & RenderObjectProxy::RENDEROBJECTSTATE_MATERIAL_CHANGED) != 0)
		{
			MaterialPerSubmeshArray matArray;
			fillMaterials(src->m_materials, matArray);

			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Material>(dstIndex) = matArray;
		}

		if ((src->_renderObjectState & RenderObjectProxy::RENDEROBJECTSTATE_MESH_CHANGED) != 0)
		{
			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Mesh>(dstIndex) = static_cast<MeshProxy*>(src->m_mesh.get())->getMeshInternal()->getID();
		}

		if ((src->_renderObjectState & RenderObjectProxy::RENDEROBJECTSTATE_TRANSFORM_CHANGED) != 0)
		{
			m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Transform>(dstIndex) = src->m_transform;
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
	MaterialPerSubmeshArray& RenderObjectManager::getMaterialForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Material>(id);
	}

	AABB& RenderObjectManager::getBoundsForId(RenderObjectId id)
	{
		return m_renderObjects.getDataEntryWithId<(size_t)RenderObjectPropertyIndex::Bounds>(id);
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
	MaterialPerSubmeshArray* RenderObjectManager::getAllMaterials()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Material>();
	}

	AABB* RenderObjectManager::getAllBounds()
	{
		return m_renderObjects.getData<(size_t)RenderObjectPropertyIndex::Bounds>();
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

	JobHandle RenderObjectManager::issueTransformAndBoundsUpdateJobs(JobSystem& pool)
	{
		constexpr size_t MAX_JOBS = 16;
		constexpr size_t MIN_ITEMS_PER_JOB = 100;
		YAPT::mat4* wMat = getAllWorldMatrices();
		YAPT::mat4* wMatInverse = getAllWorldInverseMatrices();
		MeshIndex* meshes = getAllMeshes();
		AABB* bounds = getAllBounds();
		size_t count = getNumberOfObjects();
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
				size_t index = item->entryOffset + i;
				MeshIndex meshID = item->meshes[index];
				MeshInternal* mesh = item->meshMngr->getMeshInternal(meshID);
				const mat4& t = item->transforms[index];

				const AABB& meshBounds = mesh->getBounds();

				AABB transformedBounds = AABB::createEmpty();

				for (size_t c = 0; c < 8; ++c)
				{
					float x = (c % 2) == 0 ? meshBounds.min.x : meshBounds.max.x;
					float y = ((c / 2) % 2) == 0 ? meshBounds.min.y : meshBounds.max.y;
					float z = c < 4 ? meshBounds.min.z : meshBounds.max.z;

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
			item.bounds = bounds;
			item.meshes = meshes;
			item.transforms = wMat;
			item.transformsInv = wMatInverse;
			item.entryOffset = offset;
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
}
