#pragma once

#include <Animation/Animator.h>
#include <Animation/CAnimationClip.h>
#include <Animation/CSkeleton.h>
#include <Animation/CSkin.h>
#include <Animation/PoseEvaluation.h>
#include <Animation/RootMotion.h>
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
		virtual AnimationClip* getClip() const final { return m_motion.clip.get(); }

		virtual void setTime(float seconds) final;
		virtual float getTime() const final;
		virtual void setSpeed(float speed) final;
		virtual float getSpeed() const final { return float(m_motion.speed); }

		virtual bool setRootMotion(const RootMotionSettings& settings) final;

		const CSkeleton& getSkeletonInternal() const { return *m_skeleton; }
		const CSkin& getSkinInternal(size_t index) const { return *m_skins[index]; }

		//The following are for the update, when the clips are converted. The pose at the system's current time:
		void appendSources(std::vector<PoseSource>& sources) const;
		//what the snapshot has to be calculated from before the pose, if anything. The clips are needed until then
		void takeSnapshotSources(std::vector<PoseSource>& sources, std::vector<RCObjectPtr<CAnimationClip>>& clips);
		BoneTransform* getSnapshot() { return m_snapshot.data(); }
		//since the last call
		GroundMotion takeRootMotion();

		//owned by the system
		size_t _index;
		uint32_t _pose;
		std::vector<PoseSource> _evaluatedSources;
		bool _needsEvaluation; //also when the sources are still the same

	protected:
		virtual ~CAnimator() {}
		virtual void allReferencesReleased() final;

	private:
		//Calculated from the clock and never added up, so it doesn't depend on the updates in between
		struct Motion
		{
			RCObjectPtr<CAnimationClip> clip; //nullptr: the rest pose
			bool loop = false;
			double speed = 1.0;
			double startTime = 0.0; //within the clip, when the clock was at startClock
			double startClock = 0.0;

			double getClipTime(double clock) const;
		};

		void continueFrom(double clipTime);
		//of the current motion, the one before has the rest
		float getFadeWeight(double clock) const;
		void takeSnapshot();
		PoseSource makeSource(const Motion& motion, double clock, float weight) const;

		const RootMotionTrack* getRootMotionTrack(const Motion& motion) const;
		GroundMotion calculateMovement(const Motion& motion, double from, double to) const;
		GroundMotion calculateMovement(double from, double to) const;
		void settleRootMotion();

		RCObjectPtr<CAnimationSystem> m_system;
		RCObjectPtr<CSkeleton> m_skeleton;
		std::vector<RCObjectPtr<CSkin>> m_skins;

		Motion m_motion;
		bool m_hasPlayed;

		//what fades out, kept for when the clock is set back
		Motion m_previousMotion;
		double m_fadeStart;
		double m_fadeDuration;

		//replaces the previous motion when a fade was interrupted
		bool m_fadesFromSnapshot;
		std::vector<BoneTransform> m_snapshot;
		GroundMotion m_snapshotVelocity; //per second
		std::vector<PoseSource> m_snapshotSources; //empty when the snapshot is up to date
		std::vector<RCObjectPtr<CAnimationClip>> m_snapshotClips;

		RootMotionMode m_rootMotionMode;
		bool m_extractTurning;
		uint32_t m_rootMotionBone; //INVALID_BONE: depends on the clip
		GroundMotion m_rootMotion; //until m_rootMotionClock
		double m_rootMotionClock;
	};
}
