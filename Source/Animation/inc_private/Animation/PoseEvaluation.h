#pragma once

#include <Animation/Skeleton.h>
#include <Math/AABB.h>

namespace YAPT
{
	class BoundClip;
	class CSkeleton;
	class CSkin;

	//everything here runs in jobs: no locks, no allocations
	namespace PoseEvaluation
	{
		//relative to the parent bones. clip nullptr: the rest pose
		void calculateLocalPose(const CSkeleton& skeleton, const BoundClip* clip, double time, BoneTransform* pose);
		//in model space
		void calculateBoneMatrices(const CSkeleton& skeleton, const BoneTransform* pose, mat3x4p* boneMatrices);
		void calculateJointMatrices(const CSkin& skin, const mat3x4p* boneMatrices, mat3x4p* jointMatrices);
		//of the skin's geometry
		AABB calculateBounds(const CSkin& skin, const mat3x4p* jointMatrices);
	}
}
