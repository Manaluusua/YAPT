#ifndef YAPT_SHARED_MATERIALMANAGER_H
#define YAPT_SHARED_MATERIALMANAGER_H
#include <vector>
#include <Renderer/CommonDefines.h>

#include <Renderer/Material.h>
#include <Common/BubbleArray.h>
#include <Renderer/Shared/MaterialInternal.h>
#include <Common/GrowingMultiProducerPendingList.h>
namespace YAPT
{
	

	class MaterialProxy;
	class MaterialManager
	{
		friend class MaterialProxy;
	public:
		typedef BubbleArray<MaterialInternal>::Iterator MaterialIterator;
		typedef BubbleArray<MaterialInternal>::ConstIterator ConstMaterialIterator;

		MaterialManager();
		~MaterialManager();

		MaterialProxy* createMaterial();
		void materialReleased(MaterialProxy* obj);

		void commitChanges();

		RENDERER_MODULE_INTERFACE MaterialInternal* getMaterialInternal(MaterialIndex id);

		RENDERER_MODULE_INTERFACE void getCreatedEntries(const MaterialIndex*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getDestroyedEntries(const MaterialIndex*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getModifiedEntries(const MaterialIndex*& ids, size_t& numberOfEntries) const;

		MaterialIterator getMaterialIterator() { return m_materials.getIterator(); }
		ConstMaterialIterator getMaterialIterator() const { return m_materials.getConstIterator(); }
		RENDERER_MODULE_INTERFACE size_t getHighestAllocatedIndex() const;
		RENDERER_MODULE_INTERFACE size_t getActiveEntriesCount() const;

		RENDERER_MODULE_INTERFACE bool hasChanges() const;
		//a modified material turned alpha testing on or off during the last commit
		RENDERER_MODULE_INTERFACE bool hasAlphaMaskChanges() const;

	private:
		void materialChanged(MaterialProxy* obj);
		void addToChangedListIfNotAdded(MaterialProxy* obj);

		MaterialIndex createMaterialEntry(const MaterialProxy* proxy);
		void replicateChanges(const MaterialProxy* src, MaterialInternal& dst);

		std::vector<MaterialIndex> m_createdEntries;
		std::vector<MaterialIndex> m_modifiedEntries;
		std::vector<MaterialIndex> m_destroyedEntries;
		bool m_alphaMaskChanged = false;

		BubbleArray<MaterialInternal> m_materials;

		GrowingMultiProducerPendingList<MaterialProxy*> m_changedMaterials;

	};
}

#endif