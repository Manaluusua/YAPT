#pragma once

#include <Common/RCObject.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	class AnimationClip;
	class Skeleton;
	class Skin;

	struct PlaySettings
	{
		bool loop = true; //otherwise the clip holds its last frame, or the first one when it plays backwards
		float speed = 1.f; //0 holds the pose, negative speeds play backwards
		float startTime = 0.f; //in seconds, within the clip
		//in seconds, the pose before fades into the clip. The first clip of an animator starts at once
		float fadeDuration = 0.f;
	};

	//what happens to the movement of a clip on the ground plane (x and z)
	enum class RootMotionMode : uint32_t
	{
		KEEP, //the clip is played as it is
		EXTRACT, //the pose stays where the clip begins, and the movement is handed over in AnimationUpdateResult::rootMotions
		REMOVE //the pose stays where the clip begins
	};

	struct RootMotionSettings
	{
		RootMotionMode mode = RootMotionMode::KEEP;
		bool withTurning = false; //also what the clip turns around the up axis (y)
		//that carries everything that moves. nullptr: the topmost one that the clip moves
		const char* boneName = nullptr;
	};

	//plays clips on one skeleton, made by AnimationSystem::createAnimator. Shows the rest pose until something is played
	class Animator : public RCObject
	{
	public:
		virtual Skeleton* getSkeleton() const = 0;
		virtual size_t getSkinCount() const = 0;
		virtual Skin* getSkin(size_t index) const = 0;

		//the clip's skeleton has to have the same bones and rest pose, otherwise an error is logged and nothing changes. nullptr: the rest pose
		virtual void play(AnimationClip* clip, const PlaySettings& settings) = 0;
		virtual AnimationClip* getClip() const = 0;

		//in seconds, within the clip
		virtual void setTime(float seconds) = 0;
		virtual float getTime() const = 0;
		//continues from the current time
		virtual void setSpeed(float speed) = 0;
		virtual float getSpeed() const = 0;

		//acts at once, so set it before something is played. false and a logged error when the skeleton doesn't have the bone
		virtual bool setRootMotion(const RootMotionSettings& settings) = 0;

	protected:
		virtual ~Animator() {}
	};
}
