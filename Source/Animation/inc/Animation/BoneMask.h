#pragma once

#include <Animation/CommonDefines.h>
#include <Common/RCObject.h>
#include <stddef.h>

namespace YAPT
{
	class Skeleton;

	//how much of a layer the bones of a skeleton get, see Animator::addLayer
	class BoneMask : public RCObject
	{
	public:
		virtual Skeleton* getSkeleton() const = 0;
		//from 0 to 1
		virtual float getWeight(size_t bone) const = 0;

	protected:
		virtual ~BoneMask() {}
	};

	//A weight also counts for the bones below, down to the next one that is named here. All other bones get 0. weights nullptr: 1 for every name.
	//nullptr and a logged error when the skeleton doesn't have a bone
	ANIMATION_MODULE_INTERFACE BoneMask* createBoneMask(Skeleton* skeleton, const char* const* boneNames, const float* weights, size_t count);
}
