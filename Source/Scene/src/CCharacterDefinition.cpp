#include <Scene/CCharacterDefinition.h>
#include <Common/Logger.h>
#include <algorithm>
#include <assert.h>

namespace YAPT
{
	CharacterDefinition* createCharacterDefinition(Skeleton* skeleton, Skin* const* skins, size_t skinCount, const CharacterPart* parts, size_t partCount)
	{
		for (size_t i = 0; i < partCount; ++i)
		{
			if (parts[i].skinIndex >= skinCount)
			{
				YAPT_LOG_ERROR("Part %zu of a character with skeleton %s has no skin", i, skeleton->getName());
				return nullptr;
			}
		}
		for (size_t i = 0; i < skinCount; ++i)
		{
			if (skins[i]->getSkeleton() != skeleton)
			{
				YAPT_LOG_ERROR("Skin %zu of a character is not made for its skeleton %s", i, skeleton->getName());
				return nullptr;
			}
			if (std::none_of(parts, parts + partCount, [i](const CharacterPart& part) { return part.skinIndex == i; }))
			{
				YAPT_LOG_ERROR("Skin %zu of a character with skeleton %s has no part", i, skeleton->getName());
				return nullptr;
			}
		}
		return new CCharacterDefinition(skeleton, skins, skinCount, parts, partCount);
	}

	CCharacterDefinition::CCharacterDefinition(Skeleton* skeleton, Skin* const* skins, size_t skinCount, const CharacterPart* parts, size_t partCount)
		:m_skeleton(skeleton),
		m_meshesOfSkins(skinCount)
	{
		m_skins.assign(skins, skins + skinCount);
		m_parts.assign(parts, parts + partCount);
		m_meshes.reserve(partCount);
		for (const CharacterPart& part : m_parts)
		{
			m_meshes.push_back(part.mesh);
			Vector<Mesh*>& meshes = m_meshesOfSkins[part.skinIndex];
			if (std::find(meshes.begin(), meshes.end(), part.mesh) == meshes.end())
			{
				meshes.push_back(part.mesh);
			}
		}
	}

	Skin* CCharacterDefinition::getSkin(size_t index) const
	{
		assert(index < m_skins.size());
		return m_skins[index].get();
	}

	const CharacterPart& CCharacterDefinition::getPart(size_t index) const
	{
		assert(index < m_parts.size());
		return m_parts[index];
	}
}
