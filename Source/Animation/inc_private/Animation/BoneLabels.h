#pragma once

#include <Common/Vector.h>
#include <stdint.h>
#include <string>

namespace YAPT
{
	class CSkeleton;

	enum class BoneRole : uint8_t
	{
		NONE,
		HIPS,
		SPINE,
		NECK,
		HEAD,
		SHOULDER,
		UPPER_ARM,
		FOREARM,
		HAND,
		UPPER_LEG,
		LOWER_LEG,
		FOOT,
		TOES,
		THUMB,
		INDEX_FINGER,
		MIDDLE_FINGER,
		RING_FINGER,
		LITTLE_FINGER
	};

	enum class BodySide : uint8_t
	{
		CENTER,
		LEFT,
		RIGHT
	};

	struct BoneLabel
	{
		std::string name; //lower case, without prefixes, separators, side and number
		BodySide side = BodySide::CENTER;
		int number = -1; //the first one in the name
		//Only one bone per side has it. Except for SPINE and NECK, which are chains, and fingers, which have one bone per number
		BoneRole role = BoneRole::NONE;
	};

	//from the names of the bones, and from the hierarchy where the names don't say enough. One label per bone
	Vector<BoneLabel> labelBones(const CSkeleton& skeleton);

	//also true for the bone itself
	bool isSameOrBelow(const CSkeleton& skeleton, uint32_t bone, uint32_t ancestor);
}
