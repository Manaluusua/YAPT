#pragma once

#include <Animation/AnimationSystem.h>
#include <Animation/PoseEvaluation.h>
#include <Animation/Skeleton.h>
#include <Common/RCObjectPtr.h>
#include <vector>

namespace YAPT
{
	class CAnimationClip;
	class CAnimator;

	class CAnimationSystem final : public AnimationSystem
	{
	public:
		static constexpr uint32_t INVALID_POSE = uint32_t(-1);

		CAnimationSystem();

		virtual Animator* createAnimator(Skeleton* skeleton, Skin* const* skins, size_t skinCount) final;

		virtual void setPlaying(bool playing) final;
		virtual bool isPlaying() const final { return m_isPlaying; }

		virtual void setTime(double seconds) final;
		virtual void step(double seconds) final;
		virtual double getTime() const final { return m_time; }
		virtual void setTimeScale(double scale) final;

		virtual AnimationUpdateResult update(float timeSinceLastUpdateInSeconds, JobScheduler* jobs) final;

		void animatorReleased(CAnimator* animator);
		//converted by the next update
		void requestClip(CAnimationClip* clip);
		//jobs nullptr: on this thread, for calls between two updates that can't wait
		void convertRequestedClips(JobScheduler* jobs);
		bool isUpdating() const { return m_isUpdating; }

	protected:
		virtual ~CAnimationSystem();

	private:
		static constexpr size_t MAX_BATCHES = MAX_JOBS_PER_UPDATE / 2; //clips and poses
		static constexpr size_t MIN_POSES_PER_BATCH = 16;
		static constexpr double MAX_TIME_STEP = 0.25;

		struct Batch;
		typedef void (CAnimationSystem::*BatchFunction)(const Batch& batch);
		struct Batch
		{
			CAnimationSystem* system;
			BatchFunction function;
			size_t index;
			size_t begin;
			size_t end;
		};

		struct DuePose
		{
			CAnimator* animator;
			size_t firstSnapshotSource;
			size_t firstSource; //the snapshot's end here
			size_t endSource;
			size_t firstUpdate; //one per skin
			size_t firstMatrix; //of all skins
		};

		void assignPoses();
		void collectDuePoses();
		static size_t getBatchCount(size_t itemCount, size_t minItemsPerBatch);
		void runInBatches(JobScheduler* jobs, size_t itemCount, size_t minItemsPerBatch, BatchFunction function);
		static void runBatch(void* batch);
		void convertClips(const Batch& batch);
		void evaluatePoses(const Batch& batch);

		std::vector<CAnimator*> m_animators;
		bool m_isPlaying;
		double m_time;
		double m_timeScale;
		bool m_isUpdating;

		uint32_t m_poseCount; //ids handed out so far
		std::vector<uint32_t> m_freePoses;
		std::vector<uint32_t> m_releasedPoses; //since the last update
		std::vector<uint32_t> m_unusedPoses; //in the result of the last update
		std::vector<AnimatorPoseChange> m_changedAnimators;
		std::vector<RootMotion> m_rootMotions;

		std::vector<RCObjectPtr<CAnimationClip>> m_requestedClips;
		std::vector<CAnimationClip*> m_clipsToConvert;
		std::vector<DuePose> m_duePoses;
		std::vector<PoseSource> m_sources;
		std::vector<RCObjectPtr<CAnimationClip>> m_snapshotClips; //nobody else may need them anymore
		std::vector<PoseUpdate> m_poseUpdates;
		std::vector<mat3x4p> m_jointMatrices;

		//per batch, for the largest skeleton that is due. Two poses each
		size_t m_scratchBoneCount;
		std::vector<BoneTransform> m_scratchPoses;
		std::vector<mat3x4p> m_scratchMatrices;
		Batch m_batches[MAX_BATCHES];
	};
}
