#pragma once

#include <Scene/CharacterObject.h>
#include <Scene/CCharacterDefinition.h>
#include <Scene/Impl/CRenderableObject.h>
#include <Animation/Animator.h>
#include <Common/RCObjectPtr.h>
#include <vector>

namespace YAPT
{
	class CharacterManager;

	class CCharacterObject final : public CharacterObject
	{
	public:
		CCharacterObject(Renderer* renderer, RefreshQueue<CRenderableObject>* refreshQueue, CharacterManager* manager, CCharacterDefinition* definition);
		~CCharacterObject();

		virtual CharacterDefinition* getDefinition() const final { return m_definition.get(); }
		virtual Animator* getAnimator() const final { return m_animator.get(); }
		virtual size_t getPartCount() const final { return m_parts.size(); }
		virtual RenderableObject* getPart(size_t index) const final;

		CCharacterDefinition* getDefinitionInternal() const { return m_definition.get(); }
		//one slot per skin
		void setPoseSlots(const std::vector<RCObjectPtr<PoseSlot>>& slots);

	private:
		RCObjectPtr<CharacterManager> m_manager;
		RCObjectPtr<CCharacterDefinition> m_definition;
		RCObjectPtr<Animator> m_animator;
		std::vector<RCObjectPtr<CRenderableObject>> m_parts;
	};
}
