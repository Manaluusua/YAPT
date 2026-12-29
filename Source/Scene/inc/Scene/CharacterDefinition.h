#pragma once

#include "CommonDefines.h"
#include <Common/RCObject.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	class Mesh;
	class Skeleton;
	class Skin;

	struct CharacterPart
	{
		Mesh* mesh; //with joints and weights, see Renderer::createPoseSlot
		uint32_t skinIndex; //of the definition's skins
	};

	//what all copies of a character share
	class CharacterDefinition : public RCObject
	{
	public:
		virtual Skeleton* getSkeleton() const = 0;
		virtual size_t getSkinCount() const = 0;
		virtual Skin* getSkin(size_t index) const = 0;
		virtual size_t getPartCount() const = 0;
		virtual const CharacterPart& getPart(size_t index) const = 0;

	protected:
		virtual ~CharacterDefinition() {}
	};

	//nullptr and a logged error when a skin is made for another skeleton or no part uses it
	SCENE_MODULE_INTERFACE CharacterDefinition* createCharacterDefinition(Skeleton* skeleton, Skin* const* skins, size_t skinCount, const CharacterPart* parts, size_t partCount);
}
