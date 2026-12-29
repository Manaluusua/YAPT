#pragma once

#include <Animation/CommonDefines.h>
#include <Animation/Retargeting.h>
#include <Common/RCObject.h>
#include <Math/Math.h>
#include <Math/AABB.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	class Animator;
	class JobScheduler;
	class Skeleton;
	class Skin;
	class SkinningGroup;
	struct SkinningGroupSettings;

	//one per pose and skin
	struct PoseUpdate
	{
		uint32_t pose;
		uint32_t skinIndex; //of the animator's skins
		const mat3x4p* jointMatrices;
		size_t jointCount;
		AABB bounds; //in model space
	};

	struct AnimatorPoseChange
	{
		Animator* animator;
		uint32_t pose;
	};

	//how an animator moved since the last update, seen from where it was, in model space
	struct RootMotion
	{
		Animator* animator;
		vec3p translation; //on the ground plane
		float turn; //around the up axis (y) in radians, before the translation
	};

	//everything stays valid until the next update
	struct AnimationUpdateResult
	{
		const PoseUpdate* poses;
		size_t poseCount;
		//Animators that show another pose than before, new ones included. In a skinning group several can show the same one
		const AnimatorPoseChange* changedAnimators;
		size_t changedAnimatorCount;
		//ids of poses that nobody shows anymore. They are not used again before the next update
		const uint32_t* unusedPoses;
		size_t unusedPoseCount;
		//of the animators with RootMotionMode::EXTRACT that moved
		const RootMotion* rootMotions;
		size_t rootMotionCount;
	};

	struct AnimationStats
	{
		size_t animatorCount;
		size_t poseCount; //that are shown
		size_t sharedPoseCount; //by more than one animator
		size_t evaluatedVertexCount; //of the meshes that show the evaluated poses
		size_t waitingPoseCount; //that were due, but exceeded the limit
	};

	/**
		The clock and all animators that follow it. Poses are only evaluated when they change, so a stopped system soon returns nothing.
		The system, its animators and the clips they play belong to one thread, the evaluation runs in jobs that update waits for.
	*/
	class AnimationSystem : public RCObject
	{
	public:
		//that one update submits at most, without dependencies
		static constexpr size_t MAX_JOBS_PER_UPDATE = 192;

		//nullptr and a logged error when a skin is made for another skeleton.
		//shareKey: animators with the same one have the same skins, and can share poses in a skinning group. nullptr: never shares
		virtual Animator* createAnimator(Skeleton* skeleton, Skin* const* skins, size_t skinCount, const void* shareKey = nullptr) = 0;

		virtual SkinningGroup* createSkinningGroup(const SkinningGroupSettings& settings) = 0;
		//For comparisons. false: every member of a group gets a pose of its own, but plays at the same times as before
		virtual void setSharingEnabled(bool enabled) = 0;
		//Of all groups. A group without a rate counts as 60 when the scale is below 1
		virtual void setUpdateRateScale(float scale) = 0;
		//Poses in groups wait when an update would exceed this, the ones that are large on screen or have waited for long go first. Counts the vertices of Skin::addGeometry.
		//At least one of them is evaluated per update, and everything outside of groups and new poses always are. 0: no limit
		virtual void setMaxVerticesPerUpdate(size_t vertexCount) = 0;

		//Stopped: updates don't move the clock. All poses reach its time in the next update then, also the ones that aren't due. The same goes for setTime and step
		virtual void setPlaying(bool playing) = 0;
		virtual bool isPlaying() const = 0;

		//in seconds. Also work while the system is stopped, the next update shows the result
		virtual void setTime(double seconds) = 0;
		virtual void step(double seconds) = 0;
		virtual double getTime() const = 0;

		//speed of the clock, 1 by default. Counts for update, not for step
		virtual void setTimeScale(double scale) = 0;

		//How clips of one skeleton play on another one, for these two and all skeletons that are equal to them. Clips that are already playing change too.
		//false and a logged error when a skeleton doesn't have a bone, or when the skeletons are equal
		virtual bool setRetargetSettings(Skeleton* source, Skeleton* target, const RetargetSettings& settings) = 0;
		virtual RetargetReport getRetargetReport(Skeleton* source, Skeleton* target) = 0;

		//moves the clock by at most 0.25 seconds before scaling, so that a pause doesn't make everything jump
		virtual AnimationUpdateResult update(float timeSinceLastUpdateInSeconds, JobScheduler* jobs) = 0;
		//of the last update
		virtual AnimationStats getStats() const = 0;

	protected:
		virtual ~AnimationSystem() {}
	};

	ANIMATION_MODULE_INTERFACE AnimationSystem* createAnimationSystem();
}
