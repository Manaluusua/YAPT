#pragma once

#include <Animation/Animator.h>
#include <Animation/CAnimationClip.h>
#include <Animation/RootMotion.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>

namespace YAPT
{
	//a value that changes linearly with the clock
	struct Fade
	{
		float from = 1.f;
		float to = 1.f;
		double start = 0.0;
		double duration = 0.0;

		float getValue(double clock) const;
		double getEnd() const { return start + duration; }
		//the movement of things that fade is blended in steps with a constant weight. The end of the one at a time before the end of the fade
		double getStepEnd(double clock) const;
	};

	//where root motion comes from
	struct RootMotionSource
	{
		const CSkeleton* skeleton;
		uint32_t bone; //INVALID_BONE: depends on the clip
		bool withTurning;
	};

	struct MotionClip
	{
		RCObjectPtr<CAnimationClip> clip;
		RCObjectPtr<CAnimationClip> reference; //nullptr: the clip is played as it is, otherwise as the difference from a pose of this one
		float referenceTime;
		RCObjectPtr<BoundClip> samples; //for the skeleton of the animator
		double phaseOffset;
		//at the ends of the fade, all of the motion have a sum of 1
		float startWeight;
		float endWeight;
	};

	//One clip, or several that go through their loops in step. Everything is calculated from the clock and never added up,
	//so it doesn't depend on the updates in between
	class Motion
	{
	public:
		Motion(); //shows nothing
		Motion(Vector<MotionClip>&& clips, const PlaySettings& settings, double clock);

		const Vector<MotionClip>& getClips() const { return m_clips; }
		Vector<MotionClip>& getClips() { return m_clips; }
		float getWeight(const MotionClip& clip, double clock) const;
		double getClipTime(const MotionClip& clip, double clock) const { return getClipTimeAt(clip, getPosition(clock)); }

		double getTime(double clock) const;
		void setTime(double seconds, double clock);
		double getSpeed() const { return m_speed; }
		void setSpeed(double speed, double clock);
		//one per clip, with a sum of 1
		void setWeights(const Vector<float>& weights, double fadeDuration, double clock);

		//for a motion that doesn't loop: it becomes invisible at its end instead of holding the last frame
		void setFadeOut(double duration);
		float getEndWeight(double clock) const;

		//from can't be after to
		GroundMotion calculateMovement(const RootMotionSource& source, double from, double to) const;

	private:
		//The position is in seconds of the first clip that has a length, the others follow it
		double getPosition(double clock) const;
		double getClipTimeAt(const MotionClip& clip, double position) const;
		//how fast the position moves at speed 1, so that the loops per second are the average of the clips
		double calculateRate(float MotionClip::* weight) const;
		//continues from here without a change
		void restart(double clock);
		double getRemainingLength(double clock) const;

		GroundMotion calculateMovement(const RootMotionSource& source, const MotionClip& clip, double from, double to) const;
		GroundMotion calculateMovementAt(const RootMotionSource& source, double weightClock, double from, double to) const;

		Vector<MotionClip> m_clips;
		size_t m_leadingClip;
		double m_length;
		bool m_loop;
		double m_speed;

		double m_startPosition;
		double m_startRate;
		double m_endRate;
		Fade m_weightFade; //starts when the position is m_startPosition

		bool m_fadesOut;
		double m_fadeOutDuration;
		double m_fadeOutLength; //of the position
	};
}
