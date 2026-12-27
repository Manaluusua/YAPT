#pragma once

#include <Animation/Animator.h>
#include <Animation/Skeleton.h>
#include <Math/AABB.h>
#include <vector>

namespace YAPT
{
	class BoundClip;
	class CBoneMask;
	class CSkeleton;
	class CSkin;
	class RootMotionTrack;

	//The weighted average of what a layer shows for a bone. A weight below 1 lets the pose below the layer through,
	//so bones that no clip of the layer animates stay as they are
	struct LayerBone
	{
		BoneTransform transform;
		vec3p weights; //of the rotation, the translation and the scale

		void addRotation(const quatp& rotation, float weight)
		{
			//a quaternion and its negative are the same rotation
			transform.rotation = transform.rotation + rotation * (glm::dot(transform.rotation, rotation) < 0.f ? -weight : weight);
			weights.x += weight;
		}
		void addTranslation(const vec3p& translation, float weight)
		{
			transform.translation += translation * weight;
			weights.y += weight;
		}
		void addScale(const vec3p& scale, float weight)
		{
			transform.scale += scale * weight;
			weights.z += weight;
		}
	};

	//a clip or a snapshot, one of them is nullptr
	struct PoseSource
	{
		const BoundClip* clip;
		const LayerBone* snapshot; //of all bones
		const RootMotionTrack* rootMotion; //taken out of the clip, can be nullptr
		bool withTurning;
		double time; //within the clip
		float weight;
	};

	//averages the next sources, then puts the result on top of the pose or into a snapshot
	struct PoseStep
	{
		size_t sourceCount;
		LayerMode mode;
		const CBoneMask* mask; //can be nullptr
		LayerBone* snapshot; //nullptr: the pose
	};

	//starts at the rest pose
	struct PoseRecipe
	{
		std::vector<PoseSource> sources;
		std::vector<PoseStep> steps;

		void append(const PoseRecipe& other);
		void clear();
	};

	//everything here runs in jobs: no locks, no allocations
	namespace PoseEvaluation
	{
		//of all bones each
		struct Scratch
		{
			BoneTransform* pose;
			LayerBone* layer;
		};

		//relative to the parent bones
		void calculateLocalPose(const CSkeleton& skeleton, const PoseSource* sources, const PoseStep* steps, size_t stepCount, const Scratch& scratch, BoneTransform* pose);
		//in model space
		void calculateBoneMatrices(const CSkeleton& skeleton, const BoneTransform* pose, mat3x4p* boneMatrices);
		void calculateJointMatrices(const CSkin& skin, const mat3x4p* boneMatrices, mat3x4p* jointMatrices);
		//of the skin's geometry
		AABB calculateBounds(const CSkin& skin, const mat3x4p* jointMatrices);
	}
}
