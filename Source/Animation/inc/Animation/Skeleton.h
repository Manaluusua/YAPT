#pragma once

#include <Animation/CommonDefines.h>
#include <Common/RCObject.h>
#include <Math/Math.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	constexpr uint32_t INVALID_BONE = uint32_t(-1);

	//relative to the parent bone, scale first, translation last
	struct BoneTransform
	{
		quatp rotation;
		vec3p translation;
		vec3p scale;
	};

	struct BoneDefinition
	{
		const char* name;
		uint32_t parent; //has to come before the bone, INVALID_BONE for roots
		BoneTransform rest;
	};

	class Skeleton : public RCObject
	{
	public:
		virtual const char* getName() const = 0;
		virtual size_t getBoneCount() const = 0;
		virtual const char* getBoneName(size_t bone) const = 0;
		virtual uint32_t getParent(size_t bone) const = 0;
		virtual const BoneTransform& getRestTransform(size_t bone) const = 0;
		//INVALID_BONE when there is none
		virtual uint32_t findBone(const char* name) const = 0;

	protected:
		virtual ~Skeleton() {}
	};

	//everything is copied. nullptr and a logged error when the bones are invalid
	ANIMATION_MODULE_INTERFACE Skeleton* createSkeleton(const char* name, const BoneDefinition* bones, size_t boneCount);
}
