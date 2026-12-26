#pragma once

#include <Scene/CharacterDefinition.h>
#include <Animation/Skeleton.h>
#include <Animation/Skin.h>
#include <Common/RCObjectPtr.h>
#include <Renderer/Mesh.h>
#include <vector>

namespace YAPT
{
	class CCharacterDefinition final : public CharacterDefinition
	{
	public:
		CCharacterDefinition(Skeleton* skeleton, Skin* const* skins, size_t skinCount, const CharacterPart* parts, size_t partCount);

		virtual Skeleton* getSkeleton() const final { return m_skeleton.get(); }
		virtual size_t getSkinCount() const final { return m_skins.size(); }
		virtual Skin* getSkin(size_t index) const final;
		virtual size_t getPartCount() const final { return m_parts.size(); }
		virtual const CharacterPart& getPart(size_t index) const final;

		//what goes into the pose slot of the skin
		const std::vector<Mesh*>& getMeshesOfSkin(size_t skin) const { return m_meshesOfSkins[skin]; }

	protected:
		virtual ~CCharacterDefinition() {}

	private:
		RCObjectPtr<Skeleton> m_skeleton;
		std::vector<RCObjectPtr<Skin>> m_skins;
		std::vector<CharacterPart> m_parts;
		std::vector<RCObjectPtr<Mesh>> m_meshes; //of the parts
		std::vector<std::vector<Mesh*>> m_meshesOfSkins; //without duplicates
	};
}
