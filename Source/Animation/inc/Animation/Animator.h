#pragma once

#include <Common/RCObject.h>
#include <stddef.h>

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

	protected:
		virtual ~Animator() {}
	};
}
