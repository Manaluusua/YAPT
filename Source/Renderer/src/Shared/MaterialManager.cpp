#include <Renderer/Shared/MaterialManager.h>
#include <Renderer/Shared/MaterialProxy.h>
#include <Renderer/Shared/SyncPointCheck.h>
namespace YAPT
{
	MaterialManager::MaterialManager()
		:m_changedMaterials(256)
	{

	}
	MaterialManager::~MaterialManager()
	{

	}

	MaterialProxy* MaterialManager::createMaterial()
	{
		YAPT_RENDERER_CALL();
		MaterialProxy* mat = new MaterialProxy(this);
		mat->_materialState = MaterialProxy::MATERIALSTATE_CREATED;
		*m_changedMaterials.add(1) = mat;
		return mat;
	}
	void MaterialManager::materialReleased(MaterialProxy* obj)
	{
		YAPT_RENDERER_CALL();
		addToChangedListIfNotAdded(obj);
		obj->_materialState |= MaterialProxy::MATERIALSTATE_DESTROYED;
	}

	void MaterialManager::commitChanges()
	{
		

		m_createdEntries.clear();
		m_modifiedEntries.clear();
		m_destroyedEntries.clear();
		m_alphaMaskChanged = false;
		for (MaterialProxy* mat : m_changedMaterials.getAll())
		{
			size_t matState = mat->_materialState;
			//check cornercase of being created and destroyed in the same frame
			if ((matState & MaterialProxy::MATERIALSTATE_CREATED) != 0 && (matState & MaterialProxy::MATERIALSTATE_DESTROYED) != 0)
			{
				delete mat;
				continue;
			}

			if ((matState & MaterialProxy::MATERIALSTATE_CREATED) != 0)
			{
				mat->_id = createMaterialEntry(mat);
				m_createdEntries.push_back(mat->_id);
			}
			else if ((matState & MaterialProxy::MATERIALSTATE_MODIFIED) != 0)
			{
				MaterialInternal& matEntry = m_materials.getDataEntryWithId(mat->_id);
				bool wasAlphaMasked = matEntry.getMaterialParams().alphaCutoff > 0.f;
				replicateChanges(mat, matEntry);
				m_alphaMaskChanged = m_alphaMaskChanged || wasAlphaMasked != (matEntry.getMaterialParams().alphaCutoff > 0.f);
				m_modifiedEntries.push_back(mat->_id);
			}

			if ((matState & MaterialProxy::MATERIALSTATE_DESTROYED) != 0)
			{
				m_destroyedEntries.push_back(mat->_id);
				delete mat;
				mat = nullptr;
			}

			if (mat)
			{
				mat->_materialState = MaterialProxy::MATERIALSTATE_NOCHANGES;
			}

		}

		for (auto entry : m_destroyedEntries)
		{
			m_materials.removeEntry(entry);
		}

		m_changedMaterials.clear();
		m_version.commit(hasChanges());
		if (m_alphaMaskChanged)
		{
			++m_alphaMaskVersion;
		}
	}



	MaterialInternal* MaterialManager::getMaterialInternal(MaterialIndex id)
	{
		return &m_materials.getDataEntryWithId(id);
	}

	void MaterialManager::materialChanged(MaterialProxy* obj)
	{
		YAPT_RENDERER_CALL();
		addToChangedListIfNotAdded(obj);
		obj->_materialState |= MaterialProxy::MATERIALSTATE_MODIFIED;
	}

	void MaterialManager::replicateChanges(const MaterialProxy* src, MaterialInternal& dst)
	{
		dst.setMaterialParams(src->m_materialParams);
	}

	void MaterialManager::addToChangedListIfNotAdded(MaterialProxy* obj)
	{
		if (obj->_materialState == MaterialProxy::MATERIALSTATE_NOCHANGES)
		{
			*m_changedMaterials.add(1) = obj;
		}
	}

	MaterialIndex MaterialManager::createMaterialEntry(const MaterialProxy* proxy)
	{
		MaterialIndex matIndex = m_materials.addEntry();
		replicateChanges(proxy, m_materials.getDataEntryWithId(matIndex));

		return matIndex;
	}

	void MaterialManager::getCreatedEntries(const MaterialIndex*& ids, size_t& numberOfEntries) const
	{
		ids = m_createdEntries.data();
		numberOfEntries = m_createdEntries.size();
	}

	void MaterialManager::getDestroyedEntries(const MaterialIndex*& ids, size_t& numberOfEntries) const
	{
		ids = m_destroyedEntries.data();
		numberOfEntries = m_destroyedEntries.size();
	}

	void MaterialManager::getModifiedEntries(const MaterialIndex*& ids, size_t& numberOfEntries) const
	{
		ids = m_modifiedEntries.data();
		numberOfEntries = m_modifiedEntries.size();
	}

	size_t MaterialManager::getHighestAllocatedIndex() const
	{
		return m_materials.getHighestIndexAllocated();
	}

	size_t MaterialManager::getActiveEntriesCount() const
	{
		return m_materials.getNumberOfActiveEntries();
	}

	bool MaterialManager::hasChanges() const
	{
		return m_modifiedEntries.size() > 0 || m_destroyedEntries.size() > 0 || m_createdEntries.size() > 0;
	}

	uint64_t MaterialManager::getVersion() const
	{
		return m_version.current;
	}

	uint64_t MaterialManager::getDeltaBaseVersion() const
	{
		return m_version.deltaBase;
	}

	uint64_t MaterialManager::getAlphaMaskVersion() const
	{
		return m_alphaMaskVersion;
	}
}
