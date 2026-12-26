#pragma once

#include <Animation/Animator.h>
#include <Animation/CAnimationClip.h>
#include <Animation/CSkeleton.h>
#include <Animation/CSkin.h>
#include <Common/RCObjectPtr.h>
#include <vector>

namespace YAPT
{
	class CAnimationSystem;

	class CAnimator final : public Animator
	{
	public:
		CAnimator(CAnimationSystem* system, CSkeleton* skeleton, Skin* const* skins, size_t skinCount);

		virtual Skeleton* getSkeleton() const final { return m_skeleton.get(); }
		virtual size_t getSkinCount() const final { return m_skins.size(); }
		virtual Skin* getSkin(size_t index) const final;

		virtual void play(AnimationClip* clip, const PlaySettings& settings) final;
		virtual AnimationClip* getClip() const final { return m_clip.get(); }

		virtual void setTime(float seconds) final;
		virtual float getTime() const final { return float(calculateClipTime()); }
		virtual void setSpeed(float speed) final;
		virtual float getSpeed() const final { return m_speed; }

		//at the system's current time. Calculated from the clock and never added up, so it doesn't depend on the updates in between
		double calculateClipTime() const;
		CAnimationClip* getClipInternal() const { return m_clip.get(); }
		const CSkeleton& getSkeletonInternal() const { return *m_skeleton; }
		const CSkin& getSkinInternal(size_t index) const { return *m_skins[index]; }

		//owned by the system
		size_t _index;
		uint32_t _pose;
		double _evaluatedTime;
		bool _needsEvaluation; //also when the time is still the same

	protected:
		virtual ~CAnimator() {}
		virtual void allReferencesReleased() final;

	private:
		void continueFrom(double clipTime);

		RCObjectPtr<CAnimationSystem> m_system;
		RCObjectPtr<CSkeleton> m_skeleton;
		std::vector<RCObjectPtr<CSkin>> m_skins;

		RCObjectPtr<CAnimationClip> m_clip;
		bool m_loop;
		float m_speed;
		double m_startClipTime; //when the clock was at m_startClock
		double m_startClock;
	};
}
