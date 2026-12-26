#pragma once

#include <Animation/CommonDefines.h>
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

	//everything stays valid until the next update
	struct AnimationUpdateResult
	{
		const PoseUpdate* poses;
		size_t poseCount;
		//animators that show another pose than before, new ones included
		const AnimatorPoseChange* changedAnimators;
		size_t changedAnimatorCount;
		//ids of poses that nobody shows anymore. They are not used again before the next update
		const uint32_t* unusedPoses;
		size_t unusedPoseCount;
	};

	/**
		The clock and all animators that follow it. Poses are only evaluated when they change, so a stopped system soon returns nothing.
		The system, its animators and the clips they play belong to one thread, the evaluation runs in jobs that update waits for.
	*/
	class AnimationSystem : public RCObject
	{
	public:
		//that one update submits at most, without dependencies
		static constexpr size_t MAX_JOBS_PER_UPDATE = 128;

		//nullptr and a logged error when a skin is made for another skeleton
		virtual Animator* createAnimator(Skeleton* skeleton, Skin* const* skins, size_t skinCount) = 0;

		//stopped: updates don't move the clock
		virtual void setPlaying(bool playing) = 0;
		virtual bool isPlaying() const = 0;

		//in seconds. Also work while the system is stopped, the next update shows the result
		virtual void setTime(double seconds) = 0;
		virtual void step(double seconds) = 0;
		virtual double getTime() const = 0;

		//moves the clock by at most 0.25 seconds, so that a pause doesn't make everything jump
		virtual AnimationUpdateResult update(float timeSinceLastUpdateInSeconds, JobScheduler* jobs) = 0;

	protected:
		virtual ~AnimationSystem() {}
	};

	ANIMATION_MODULE_INTERFACE AnimationSystem* createAnimationSystem();
}
