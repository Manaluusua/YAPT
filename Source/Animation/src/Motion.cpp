#include <Animation/Motion.h>
#include <Animation/BoundClip.h>
#include <assert.h>
#include <limits>
#include <utility>

namespace YAPT
{
	namespace
	{
		constexpr double MOVEMENT_STEPS_PER_SECOND = 60.0;
		constexpr double ALWAYS = -std::numeric_limits<double>::infinity();

		//of a grid that starts at 0
		double getNextStep(double value, double stepsPerUnit)
		{
			return (glm::floor(value * stepsPerUnit + 1e-6) + 1.0) / stepsPerUnit;
		}
	}

	float Fade::getValue(double clock) const
	{
		if (clock >= getEnd()) return to;
		if (clock <= start) return from;
		return from + (to - from) * float((clock - start) / duration);
	}

	double Fade::getStepEnd(double clock) const
	{
		return clock < start ? start : glm::min(start + getNextStep(clock - start, MOVEMENT_STEPS_PER_SECOND), getEnd());
	}

	Motion::Motion()
		:m_leadingClip(0),
		m_length(0.0),
		m_loop(false),
		m_speed(1.0),
		m_startPosition(0.0),
		m_startRate(1.0),
		m_endRate(1.0),
		m_isFollowing(false),
		m_catchUpStart(0.0),
		m_catchUpEnd(0.0),
		m_catchUpOffset(0.0),
		m_fadesOut(false),
		m_fadeOutDuration(0.0),
		m_fadeOutLength(0.0)
	{
	}

	Motion::Motion(Vector<MotionClip>&& clips, const PlaySettings& settings, double clock)
		:Motion()
	{
		m_clips = std::move(clips);
		if (m_clips.size() == 1) m_clips[0].phaseOffset = 0.0; //there is nothing to be ahead of
		m_loop = settings.loop;
		m_speed = settings.speed;
		for (size_t i = 0; i < m_clips.size() && m_length == 0.0; ++i)
		{
			m_leadingClip = i;
			m_length = m_clips[i].clip->getDuration();
		}
		m_loop = m_loop || m_length == 0.0;
		m_startRate = m_endRate = calculateRate(&MotionClip::endWeight);
		m_weightFade.start = clock;
		setTime(settings.startTime, clock);
	}

	float Motion::getWeight(const MotionClip& clip, double clock) const
	{
		const float t = m_weightFade.getValue(clock);
		return t == 1.f ? clip.endWeight : clip.startWeight + (clip.endWeight - clip.startWeight) * t;
	}

	double Motion::getPosition(double clock) const
	{
		if (m_length == 0.0) return 0.0;

		double position;
		if (m_isFollowing && clock >= m_catchUpStart)
		{
			position = m_bucketTime.getPosition(clock);
			if (clock < m_catchUpEnd)
			{
				position += m_catchUpOffset * ((m_catchUpEnd - clock) / (m_catchUpEnd - m_catchUpStart));
			}
		}
		else
		{
			position = getOwnPosition(clock);
		}
		return m_loop ? position : glm::clamp(position, 0.0, m_length);
	}

	double Motion::getOwnPosition(double clock) const
	{
		//while the weights fade the rate changes linearly
		const double elapsed = clock - m_weightFade.start;
		const double fading = glm::clamp(elapsed, 0.0, m_weightFade.duration);
		double progress = m_startRate * glm::min(elapsed, 0.0);
		if (fading > 0.0)
		{
			progress = (m_startRate + 0.5 * (m_endRate - m_startRate) * (fading / m_weightFade.duration)) * fading;
		}
		progress += m_endRate * glm::max(elapsed - m_weightFade.duration, 0.0);

		return m_startPosition + progress * m_speed;
	}

	double Motion::getClipTime(const MotionClip& clip, double clock) const
	{
		return getClipTimeAt(clip, getPosition(clock));
	}

	double Motion::getBucketOffset(const BucketTime& time, double clock) const
	{
		if (m_length == 0.0) return 0.0;
		const double position = getPosition(clock);
		const double bucketPosition = time.getPosition(clock);
		const double offset = position - bucketPosition;
		if (m_loop) return offset - glm::round(offset / m_length) * m_length;
		return glm::clamp(bucketPosition, 0.0, m_length) == position ? 0.0 : offset;
	}

	void Motion::follow(const BucketTime& time, double clock, double catchUpDuration)
	{
		assert(m_clips.size() == 1);
		m_catchUpOffset = getBucketOffset(time, clock);
		m_catchUpStart = catchUpDuration > 0.0 ? clock : ALWAYS;
		m_catchUpEnd = catchUpDuration > 0.0 ? clock + catchUpDuration : ALWAYS;
		m_bucketTime = time;
		m_isFollowing = true;
	}

	void Motion::stopFollowing(double clock)
	{
		if (m_isFollowing) restart(clock);
	}

	bool Motion::hasBucketEnded(double clock) const
	{
		const double position = m_bucketTime.getPosition(clock);
		return !m_loop && (m_bucketTime.speed > 0.0 ? position >= m_length : position <= 0.0);
	}

	bool Motion::getBucket(double clock, Bucket& bucket) const
	{
		if (!isAtBucket(clock)) return false;
		bucket = m_bucketTime.bucket;
		if (hasBucketEnded(clock)) bucket.index = END_OF_CLIP;
		return true;
	}

	bool Motion::hasSettled(double clock) const
	{
		return !m_isFollowing || (isAtBucket(clock) && (m_loop || hasBucketEnded(clock)));
	}

	double Motion::getClipTimeAt(const MotionClip& clip, double position) const
	{
		if (m_length == 0.0) return 0.0;

		double time = position + clip.phaseOffset * m_length;
		if (m_loop)
		{
			time -= glm::floor(time / m_length) * m_length;
		}
		const double duration = clip.clip->getDuration();
		return glm::min(glm::clamp(time, 0.0, m_length) * (duration / m_length), duration);
	}

	double Motion::calculateRate(float MotionClip::* weight) const
	{
		double rate = 0.0;
		double weightSum = 0.0;
		for (const MotionClip& clip : m_clips)
		{
			const double duration = clip.clip->getDuration();
			if (duration == 0.0) continue; //a pose has no loops
			rate += clip.*weight * (m_length / duration);
			weightSum += clip.*weight;
		}
		return weightSum > 0.0 ? rate / weightSum : 1.0;
	}

	void Motion::restart(double clock)
	{
		const double position = getPosition(clock);
		const double t = m_weightFade.getValue(clock);
		for (MotionClip& clip : m_clips)
		{
			clip.startWeight = getWeight(clip, clock);
		}
		m_startPosition = position;
		m_startRate += (m_endRate - m_startRate) * t;
		m_weightFade.duration = glm::clamp(m_weightFade.getEnd() - clock, 0.0, m_weightFade.duration);
		m_weightFade.start = clock;
		m_isFollowing = false;
	}

	double Motion::getTime(double clock) const
	{
		return m_clips.empty() ? 0.0 : getClipTime(m_clips[m_leadingClip], clock);
	}

	void Motion::setTime(double seconds, double clock)
	{
		restart(clock);
		m_startPosition = m_clips.empty() ? seconds : seconds - m_clips[m_leadingClip].phaseOffset * m_length;
		if (m_fadesOut) setFadeOut(m_fadeOutDuration);
	}

	void Motion::setSpeed(double speed, double clock)
	{
		const double weight = getEndWeight(clock);
		restart(clock);
		m_speed = speed;
		if (m_fadesOut)
		{
			//the weight must not jump, also when the motion turns around
			const double length = getRemainingLength(clock);
			m_fadeOutLength = weight == 1.0 ? glm::min(m_fadeOutDuration * glm::abs(m_speed) * m_endRate, length) :
				weight > 0.0 ? length / weight : std::numeric_limits<double>::infinity();
		}
	}

	void Motion::setWeights(const Vector<float>& weights, double fadeDuration, double clock)
	{
		restart(clock);
		for (size_t i = 0; i < m_clips.size(); ++i)
		{
			m_clips[i].endWeight = weights[i];
		}
		m_endRate = calculateRate(&MotionClip::endWeight);
		m_weightFade = { fadeDuration > 0.0 ? 0.f : 1.f, 1.f, clock, fadeDuration };
	}

	void Motion::setFadeOut(double duration)
	{
		m_fadesOut = true;
		m_fadeOutDuration = duration;
		m_fadeOutLength = duration * glm::abs(m_speed) * m_endRate;
	}

	double Motion::getRemainingLength(double clock) const
	{
		const double position = getPosition(clock);
		return m_speed < 0.0 ? position : m_length - position;
	}

	float Motion::getEndWeight(double clock) const
	{
		if (!m_fadesOut) return 1.f;
		const double length = getRemainingLength(clock);
		return m_fadeOutLength > 0.0 ? float(glm::min(length / m_fadeOutLength, 1.0)) : length > 0.0 ? 1.f : 0.f;
	}

	GroundMotion Motion::calculateMovement(const RootMotionSource& source, double from, double to) const
	{
		GroundMotion movement;
		for (double time = from; time < to;)
		{
			const bool isFading = m_weightFade.duration > 0.0 && time < m_weightFade.getEnd();
			const double end = isFading ? glm::min(m_weightFade.getStepEnd(time), to) : to;
			movement = movement * calculateMovementAt(source, 0.5 * (time + end), getPosition(time), getPosition(end));
			time = end;
		}
		return movement;
	}

	//the average of all clips, from and to are positions
	GroundMotion Motion::calculateMovementAt(const RootMotionSource& source, double weightClock, double from, double to) const
	{
		if (to < from) return invert(calculateMovementAt(source, weightClock, to, from));

		size_t visibleCount = 0;
		for (const MotionClip& clip : m_clips)
		{
			if (getWeight(clip, weightClock) > 0.f) ++visibleCount;
		}
		auto calculateAverage = [&](double begin, double end)
		{
			GroundMotion average;
			for (const MotionClip& clip : m_clips)
			{
				const double weight = getWeight(clip, weightClock);
				if (weight == 0.0) continue;
				const GroundMotion movement = calculateMovement(source, clip, begin, end);
				average.x += movement.x * weight;
				average.z += movement.z * weight;
				average.angle += movement.angle * weight;
			}
			return average;
		};
		if (from == to || visibleCount < 2 || !source.withTurning) return calculateAverage(from, to);

		//Paths that turn can only be averaged in small steps. Every loop is the same, so this takes at most two of them
		const double stepsPerSecond = glm::ceil(m_length * MOVEMENT_STEPS_PER_SECOND) / m_length;
		auto calculateInSteps = [&](double begin, double end)
		{
			GroundMotion movement;
			while (begin < end)
			{
				const double stepEnd = glm::min(getNextStep(begin, stepsPerSecond), end);
				movement = movement * calculateAverage(begin, stepEnd);
				begin = stepEnd;
			}
			return movement;
		};
		const double loops = m_loop ? glm::floor((to - from) / m_length) : 0.0;
		GroundMotion movement;
		if (loops > 0.0)
		{
			movement = repeat(calculateInSteps(from, from + m_length), loops);
		}
		return movement * calculateInSteps(from + loops * m_length, to);
	}

	GroundMotion Motion::calculateMovement(const RootMotionSource& source, const MotionClip& clip, double from, double to) const
	{
		const double duration = clip.clip->getDuration();
		const RootMotionTrack* track = clip.samples->getRootMotionTrack(*source.skeleton, source.bone);
		if (track == nullptr || duration == 0.0) return GroundMotion();

		const GroundMotion start = track->sample(getClipTimeAt(clip, from), source.withTurning);
		const GroundMotion end = track->sample(getClipTimeAt(clip, to), source.withTurning);
		auto getLoop = [&](double position) { return glm::floor((position + clip.phaseOffset * m_length) / m_length); };
		const double loops = m_loop ? getLoop(to) - getLoop(from) : 0.0;
		return getDifference(start, loops != 0.0 ? repeat(track->sample(duration, source.withTurning), loops) * end : end);
	}
}
