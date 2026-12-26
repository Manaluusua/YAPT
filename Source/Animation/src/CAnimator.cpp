#include <Animation/CAnimator.h>
#include <Animation/CAnimationSystem.h>
#include <Common/Logger.h>
#include <assert.h>

namespace YAPT
{
	CAnimator::CAnimator(CAnimationSystem* system, CSkeleton* skeleton, Skin* const* skins, size_t skinCount)
		:_index(0),
		_pose(CAnimationSystem::INVALID_POSE),
		_evaluatedTime(0.0),
		_needsEvaluation(true),
		m_system(system),
		m_skeleton(skeleton),
		m_loop(false),
		m_speed(1.f),
		m_startClipTime(0.0),
		m_startClock(0.0)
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

		m_clip = newClip;
		m_loop = settings.loop;
		m_speed = settings.speed;
		continueFrom(settings.startTime);
		_needsEvaluation = true;
	}

	void CAnimator::setTime(float seconds)
	{
		assert(!m_system->isUpdating());
		continueFrom(seconds);
	}

	void CAnimator::setSpeed(float speed)
	{
		assert(!m_system->isUpdating());
		continueFrom(calculateClipTime());
		m_speed = speed;
	}

	void CAnimator::continueFrom(double clipTime)
	{
		m_startClipTime = clipTime;
		m_startClock = m_system->getTime();
	}

	double CAnimator::calculateClipTime() const
	{
		if (m_clip.get() == nullptr) return 0.0;

		double duration = m_clip->getDuration();
		double time = m_startClipTime + (m_system->getTime() - m_startClock) * m_speed;
		if (m_loop && duration > 0.0)
		{
			time -= glm::floor(time / duration) * duration;
		}
		return glm::clamp(time, 0.0, duration);
	}

	void CAnimator::allReferencesReleased()
	{
		m_system->animatorReleased(this);
		RCObject::allReferencesReleased();
	}
}
