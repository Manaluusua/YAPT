#pragma once

#include "SceneObject.h"
#include <stddef.h>

namespace YAPT
{
	class Animator;
	class CharacterDefinition;
	class RenderableObject;

	//skinned meshes that an animator moves. The parts are children of the character's transform, the character sets their pose slots
	class CharacterObject : public SceneObject
	{
	public:
		virtual CharacterDefinition* getDefinition() const = 0;
		virtual Animator* getAnimator() const = 0;
		//in the order of the definition's parts
		virtual size_t getPartCount() const = 0;
		virtual RenderableObject* getPart(size_t index) const = 0;
		virtual ~CharacterObject() {}
	};
}
