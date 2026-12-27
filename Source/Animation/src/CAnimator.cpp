#include <Animation/CAnimator.h>
#include <Animation/CAnimationSystem.h>
#include <Common/Logger.h>
#include <assert.h>

namespace YAPT
{
	namespace
	{
		//the weights of a fade count as constant for that long when movements are blended
		constexpr double FADE_STEPS_PER_SECOND = 60.0;
	}

	CAnimator::CAnimator(CAnimationSystem* system, CSkeleton* skeleton, Skin* const* skins, size_t skinCount)
		:_index(0),
		_pose(CAnimationSystem::INVALID_POSE),
		_needsEvaluation(true),
		m_system(system),
		m_skeleton(skeleton),
		m_hasPlayed(false),
		m_fadeStart(0.0),
		m_fadeDuration(0.0),
		m_fadesFromSnapshot(false),
		m_rootMotionMode(RootMotionMode::KEEP),
		m_extractTurning(false),
		m_rootMotionBone(INVALID_BONE),
		m_rootMotionClock(system->getTime())
	{
		m_skins.reserve(skinCount);
		for (size_t i = 0; i < skinCount; ++i)
		{
			m_skins.push_back(static_cast<CSkin*>(skins[i]));
			m_skins.back()->setUsedByAnimator();
		}
	}

	Skin* CAnimator::getSkin(size_t index) const
	{
		assert(index < m_skins.size());
		return m_skins[index].get();
	}

	void CAnimator::play(AnimationClip* clip, const PlaySettings& settings)
	{
		assert(!m_system->isUpdating());

		CAnimationClip* newClip = static_cast<CAnimationClip*>(clip);
		if (newClip != nullptr && !static_cast<CSkeleton*>(newClip->getSkeleton())->isEqual(*m_skeleton))
		{
			YAPT_LOG_ERROR("Animation clip %s is made for skeleton %s and can't be played on %s", newClip->getName(), newClip->getSkeleton()->getName(), m_skeleton->getName());
			return;
		}

		settleRootMotion();
		const double fadeDuration = m_hasPlayed ? glm::max(double(settings.fadeDuration), 0.0) : 0.0;
		const float weight = getFadeWeight(m_system->getTime());
		if (fadeDuration == 0.0 || weight >= 1.f)
		{
			m_previousMotion = fadeDuration == 0.0 ? Motion() : m_motion;
			m_fadesFromSnapshot = false;
		}
		else if (weight > 0.f)
		{
			takeSnapshot();
		}
		//otherwise nothing of the current motion was visible yet, and what fades out goes on
		m_fadeStart = m_system->getTime();
		m_fadeDuration = fadeDuration;

		m_motion.clip = newClip;
		m_motion.loop = settings.loop;
		m_motion.speed = settings.speed;
		continueFrom(settings.startTime);
		if (newClip != nullptr)
		{
			m_system->requestClip(newClip);
		}
		m_hasPlayed = true;
		_needsEvaluation = true;
	}

	void CAnimator::setTime(float seconds)
	{
		assert(!m_system->isUpdating());
		settleRootMotion();
		continueFrom(seconds);
	}

	float CAnimator::getTime() const
	{
		return float(m_motion.getClipTime(m_system->getTime()));
	}

	void CAnimator::setSpeed(float speed)
	{
		assert(!m_system->isUpdating());
		settleRootMotion();
		continueFrom(m_motion.getClipTime(m_system->getTime()));
		m_motion.speed = speed;
	}

	void CAnimator::continueFrom(double clipTime)
	{
		m_motion.startTime = clipTime;
		m_motion.startClock = m_system->getTime();
	}

	double CAnimator::Motion::getClipTime(double clock) const
	{
		if (clip.get() == nullptr) return 0.0;

		double duration = clip->getDuration();
		double time = startTime + (clock - startClock) * speed;
		if (loop && duration > 0.0)
		{
			time -= glm::floor(time / duration) * duration;
		}
		return glm::clamp(time, 0.0, duration);
	}

	float CAnimator::getFadeWeight(double clock) const
	{
		return m_fadeDuration > 0.0 ? float(glm::clamp((clock - m_fadeStart) / m_fadeDuration, 0.0, 1.0)) : 1.f;
	}

	void CAnimator::takeSnapshot()
	{
		if (m_rootMotionMode != RootMotionMode::KEEP)
		{
			m_system->convertRequestedClips(nullptr);
		}
		if (m_rootMotionMode == RootMotionMode::EXTRACT)
		{
			//the character doesn't stop because its pose does
			const double clock = m_system->getTime();
			const double halfStep = 0.5 / FADE_STEPS_PER_SECOND;
			m_snapshotVelocity = calculateMovement(clock - halfStep, clock + halfStep);
			m_snapshotVelocity.x *= FADE_STEPS_PER_SECOND;
			m_snapshotVelocity.z *= FADE_STEPS_PER_SECOND;
			m_snapshotVelocity.angle *= FADE_STEPS_PER_SECOND;
		}

		std::vector<PoseSource> sources;
		appendSources(sources);
		if (!m_fadesFromSnapshot)
		{
			m_snapshotSources.clear();
			m_snapshotClips.clear();
		}
		//otherwise the first source is the last snapshot. When it wasn't calculated yet, its sources are still in the list
		m_snapshotSources.insert(m_snapshotSources.end(), sources.begin() + (m_snapshotSources.empty() ? 0 : 1), sources.end());
		for (const RCObjectPtr<CAnimationClip>& clip : { m_previousMotion.clip, m_motion.clip })
		{
			if (clip.get() != nullptr) m_snapshotClips.push_back(clip);
		}
		m_snapshot.resize(m_skeleton->getBoneCount());
		m_previousMotion = Motion();
		m_fadesFromSnapshot = true;
	}

	void CAnimator::takeSnapshotSources(std::vector<PoseSource>& sources, std::vector<RCObjectPtr<CAnimationClip>>& clips)
	{
		sources.insert(sources.end(), m_snapshotSources.begin(), m_snapshotSources.end());
		clips.insert(clips.end(), m_snapshotClips.begin(), m_snapshotClips.end());
		m_snapshotSources.clear();
		m_snapshotClips.clear();
	}

	void CAnimator::appendSources(std::vector<PoseSource>& sources) const
	{
		const double clock = m_system->getTime();
		const float weight = getFadeWeight(clock);
		if (weight < 1.f)
		{
			sources.push_back(m_fadesFromSnapshot ? PoseSource{ m_snapshot.data(), nullptr, nullptr, false, 0.0, 1.f } : makeSource(m_previousMotion, clock, 1.f));
		}
		if (weight > 0.f)
		{
			sources.push_back(makeSource(m_motion, clock, weight));
		}
	}

	PoseSource CAnimator::makeSource(const Motion& motion, double clock, float weight) const
	{
		PoseSource source;
		source.pose = m_skeleton->getRestPose();
		source.clip = motion.clip.get() != nullptr ? &motion.clip->getBoundClip() : nullptr;
		source.rootMotion = m_rootMotionMode != RootMotionMode::KEEP ? getRootMotionTrack(motion) : nullptr;
		source.withTurning = m_extractTurning;
		source.time = motion.getClipTime(clock);
		source.weight = weight;
		return source;
	}

	bool CAnimator::setRootMotion(const RootMotionSettings& settings)
	{
		assert(!m_system->isUpdating());

		const uint32_t bone = settings.boneName != nullptr ? m_skeleton->findBone(settings.boneName) : INVALID_BONE;
		if (settings.boneName != nullptr && bone == INVALID_BONE)
		{
			YAPT_LOG_ERROR("Skeleton %s has no bone %s for root motion", m_skeleton->getName(), settings.boneName);
			return false;
		}

		settleRootMotion();
		m_rootMotionMode = settings.mode;
		m_extractTurning = settings.withTurning;
		m_rootMotionBone = bone;
		m_snapshotVelocity = GroundMotion();
		_needsEvaluation = true;
		return true;
	}

	const RootMotionTrack* CAnimator::getRootMotionTrack(const Motion& motion) const
	{
		return motion.clip.get() != nullptr ? motion.clip->getBoundClip().getRootMotionTrack(*m_skeleton, m_rootMotionBone) : nullptr;
	}

	GroundMotion CAnimator::calculateMovement(const Motion& motion, double from, double to) const
	{
		const RootMotionTrack* track = getRootMotionTrack(motion);
		if (track == nullptr) return GroundMotion();

		const GroundMotion start = track->sample(motion.getClipTime(from), m_extractTurning);
		const GroundMotion end = track->sample(motion.getClipTime(to), m_extractTurning);
		const double duration = motion.clip->getDuration();
		if (!motion.loop || duration == 0.0)
		{
			return getDifference(start, end);
		}
		auto getLoop = [&](double clock) { return glm::floor((motion.startTime + (clock - motion.startClock) * motion.speed) / duration); };
		return getDifference(start, repeat(track->sample(duration, m_extractTurning), getLoop(to) - getLoop(from)) * end);
	}

	GroundMotion CAnimator::calculateMovement(double from, double to) const
	{
		//going back has to undo exactly what going forward did
		if (to < from) return invert(calculateMovement(to, from));

		GroundMotion movement;
		const double fadeEnd = m_fadeStart + m_fadeDuration;
		for (double time = from; time < to;)
		{
			if (m_fadeDuration == 0.0 || time >= fadeEnd)
			{
				return movement * calculateMovement(m_motion, time, to);
			}
			double end = m_fadeStart;
			if (time >= m_fadeStart)
			{
				const double step = glm::floor((time - m_fadeStart) * FADE_STEPS_PER_SECOND + 1e-6) + 1.0;
				end = glm::min(m_fadeStart + step / FADE_STEPS_PER_SECOND, fadeEnd);
			}
			end = glm::min(end, to);

			GroundMotion previous;
			if (m_fadesFromSnapshot)
			{
				previous.x = m_snapshotVelocity.x * (end - time);
				previous.z = m_snapshotVelocity.z * (end - time);
				previous.angle = m_snapshotVelocity.angle * (end - time);
			}
			else
			{
				previous = calculateMovement(m_previousMotion, time, end);
			}
			movement = movement * mix(previous, calculateMovement(m_motion, time, end), getFadeWeight(0.5 * (time + end)));
			time = end;
		}
		return movement;
	}

	void CAnimator::settleRootMotion()
	{
		const double clock = m_system->getTime();
		if (m_rootMotionMode == RootMotionMode::EXTRACT && clock != m_rootMotionClock)
		{
			m_system->convertRequestedClips(nullptr);
			m_rootMotion = m_rootMotion * calculateMovement(m_rootMotionClock, clock);
		}
		m_rootMotionClock = clock;
	}

	GroundMotion CAnimator::takeRootMotion()
	{
		settleRootMotion();
		const GroundMotion motion = m_rootMotion;
		m_rootMotion = GroundMotion();
		return motion;
	}

	void CAnimator::allReferencesReleased()
	{
		m_system->animatorReleased(this);
		RCObject::allReferencesReleased();
	}
}
