#pragma once

#include <Animation/Skeleton.h>
#include <Math/AABB.h>

namespace YAPT
{
	class BoundClip;
	class CSkeleton;
	class CSkin;
	class RootMotionTrack;

	//one step on the way to a pose
	struct PoseSource
	{
		const BoneTransform* pose; //of all bones
		const BoundClip* clip; //replaces the bones that it animates, can be nullptr
		const RootMotionTrack* rootMotion; //taken out of the clip, can be nullptr
		bool withTurning;
		double time; //within the clip
		float weight; //how much it replaces of the sources before it, 1 for the first one
	};

	//everything here runs in jobs: no locks, no allocations
	namespace PoseEvaluation
	{
		//relative to the parent bones. scratch: as large as the pose
		void calculateLocalPose(const CSkeleton& skeleton, const PoseSource* sources, size_t sourceCount, BoneTransform* scratch, BoneTransform* pose);
		//in model space
		void calculateBoneMatrices(const CSkeleton& skeleton, const BoneTransform* pose, mat3x4p* boneMatrices);
		void calculateJointMatrices(const CSkin& skin, const mat3x4p* boneMatrices, mat3x4p* jointMatrices);
		//of the skin's geometry
		AABB calculateBounds(const CSkin& skin, const mat3x4p* jointMatrices);
	}
}
