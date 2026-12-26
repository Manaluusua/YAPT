#include <Scene/CCharacterObject.h>
#include <Scene/CharacterManager.h>
#include <assert.h>

namespace YAPT
{
	CCharacterObject::CCharacterObject(Renderer* renderer, RefreshQueue<CRenderableObject>* refreshQueue, CharacterManager* manager, CCharacterDefinition* definition)
		:m_manager(manager),
		m_definition(definition)
	{
		m_parts.reserve(definition->getPartCount());
		for (size_t i = 0; i < definition->getPartCount(); ++i)
		{
			CRenderableObject* part = new CRenderableObject(renderer, refreshQueue);
			part->setMesh(definition->getPart(i).mesh);
			part->getTransform().setParent(&getTransform());
			m_parts.push_back(part);
			part->Release();
		}
		m_animator = m_manager->addCharacter(this);
		m_animator->Release();
	}

	CCharacterObject::~CCharacterObject()
	{
		m_manager->removeCharacter(this);
		//somebody may still hold a part, and the slots will show other characters
		for (const RCObjectPtr<CRenderableObject>& part : m_parts)
		{
			part->setPoseSlot(nullptr);
		}
	}

	RenderableObject* CCharacterObject::getPart(size_t index) const
	{
		assert(index < m_parts.size());
		return m_parts[index].get();
	}

	void CCharacterObject::setPoseSlots(const std::vector<RCObjectPtr<PoseSlot>>& slots)
	{
		for (size_t i = 0; i < m_parts.size(); ++i)
		{
			m_parts[i]->setPoseSlot(slots[m_definition->getPart(i).skinIndex].get());
		}
	}
}
