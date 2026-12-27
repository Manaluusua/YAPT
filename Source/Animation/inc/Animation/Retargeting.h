#pragma once

#include <Animation/Skeleton.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	struct BoneOverride
	{
		const char* targetBone;
		const char* sourceBone; //nullptr: the bone gets no match
	};

	//For clips of one skeleton (the source) on another one (the target) with other bone names, proportions or another rest pose
	struct RetargetSettings
	{
		//instead of what the names say
		const BoneOverride* overrides = nullptr;
		size_t overrideCount = 0;
		//Bones of the target that also move relative to their parent, such as props. The others only turn, except the hips and what is above them
		const char* const* movingBones = nullptr;
		size_t movingBoneCount = 0;
		//how far the source is turned around the up axis (y) in radians to face the same way as the target. By default it depends on where the legs are
		bool findTurn = true;
		float turn = 0.f;
	};

	enum class BoneMatchType : uint32_t
	{
		NONE, //keeps its rest pose and follows its parent
		SETTINGS,
		NAME,
		SIMILAR_NAME, //the same without prefixes, separators and case
		ROLE //another name for the same part of the body
	};

	struct BoneMatch
	{
		uint32_t sourceBone; //INVALID_BONE without a match
		BoneMatchType type;
	};

	struct RetargetReport
	{
		uint64_t id; //another one after the settings changed. 0: the skeletons are equal, so the clips are played as they are
		const BoneMatch* matches; //one per bone of the target, valid until the settings of the two skeletons change
		size_t matchCount; //without the ones of type NONE
		float turn; //see RetargetSettings
		float movementScale; //of the hips, from the lengths of the legs
	};
}
