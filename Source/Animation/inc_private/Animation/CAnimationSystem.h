#pragma once

#include <Animation/AnimationSystem.h>
#include <Animation/BoundClip.h>
#include <Animation/PoseEvaluation.h>
#include <Animation/Retargeter.h>
#include <Animation/Skeleton.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <memory>

namespace YAPT
{
	class CAnimationClip;
	class CAnimator;
	class CSkinningGroup;

	class CAnimationSystem final : public AnimationSystem
	{
	public:
		static constexpr uint32_t INVALID_POSE = uint32_t(-1);

		CAnimationSystem();

		virtual Animator* createAnimator(Skeleton* skeleton, Skin* const* skins, size_t skinCount, const void* shareKey) final;
		virtual SkinningGroup* createSkinningGroup(const SkinningGroupSettings& settings) final;
		virtual void setSharingEnabled(bool enabled) final;
		virtual void setUpdateRateScale(float scale) final;
		virtual void setMaxVerticesPerUpdate(size_t vertexCount) final;

		virtual void setPlaying(bool playing) final;
		virtual bool isPlaying() const final { return m_isPlaying; }

		virtual void setTime(double seconds) final;
		virtual void step(double seconds) final;
		virtual double getTime() const final { return m_time; }
		virtual void setTimeScale(double scale) final;

		virtual bool setRetargetSettings(Skeleton* source, Skeleton* target, const RetargetSettings& settings) final;
		virtual RetargetReport getRetargetReport(Skeleton* source, Skeleton* target) final;

		virtual AnimationUpdateResult update(float timeSinceLastUpdateInSeconds, JobScheduler* jobs) final;
		virtual AnimationStats getStats() const final;

		void animatorReleased(CAnimator* animator);
		void groupReleased(CSkinningGroup* group);
		//nullptr when the skeletons are equal, so that clips fit as they are
		Retargeter* getRetargeter(CSkeleton* source, CSkeleton* target);
		//Converted by the next update. The samples of the clip for a skeleton, or of its difference from a pose of the reference
		BoundClip* requestClip(CAnimationClip* clip, CSkeleton* skeleton);
		BoundClip* requestDifference(CAnimationClip* clip, CAnimationClip* reference, float referenceTime, CSkeleton* skeleton);
		//jobs nullptr: on this thread, for calls between two updates that can't wait
		void convertRequestedClips(JobScheduler* jobs);
		bool isUpdating() const { return m_isUpdating; }

		//for the skinning groups
		bool isSharingEnabled() const { return m_isSharingEnabled; }
		uint64_t createKindId() { return ++m_kindCount; }
		//While the poses are assigned. A new one has to be shown at once
		uint32_t createPose();
		void showPose(CAnimator& animator, uint32_t pose);
		//the animator gets a pose of its own in the next update, if it isn't given another one before
		void leavePose(CAnimator& animator);
		size_t getAnimatorCount(uint32_t pose) const { return m_poses[pose].animatorCount; }

	protected:
		virtual ~CAnimationSystem();

	private:
		static constexpr size_t MAX_BATCHES = MAX_JOBS_PER_UPDATE / 3; //clips, differences and poses
		static constexpr size_t MIN_POSES_PER_BATCH = 16;
		static constexpr double MAX_TIME_STEP = 0.25;
		static constexpr float MIN_PRIORITY_SIZE = 0.02f; //on screen, so that the ones that can't be seen get a turn too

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

		struct ClipRequest
		{
			RCObjectPtr<BoundClip> samples;
			RCObjectPtr<CAnimationClip> clip;
			const Retargeter* retargeter; //can be nullptr
			Retargeter::Scratch scratch;
		};

		struct DifferenceRequest
		{
			RCObjectPtr<BoundClip> samples;
			RCObjectPtr<BoundClip> clip;
			RCObjectPtr<BoundClip> reference;
			float referenceTime;
			RCObjectPtr<CSkeleton> skeleton;
		};

		struct Pose
		{
			size_t animatorCount = 0; //that show it
			CAnimator* evaluator = nullptr; //one of them
			float screenSize = 0.f; //the largest one of them
			PoseRecipe evaluatedRecipe;
			double evaluatedPlayTime = 0.0;
			double progress = 0.0; //due when it reaches 1
			bool needsEvaluation = false; //also when it isn't due or the recipe is still the same
		};

		struct DuePose
		{
			CAnimator* animator;
			size_t firstSource;
			size_t firstStep;
			size_t stepCount;
			size_t firstUpdate; //one per skin
			size_t firstMatrix; //of all skins
		};

		void applyGroupRules();
		void assignPoses();
		void updateAnimators();
		void collectDuePoses(double elapsedSeconds);
		bool isDue(Pose& pose, double elapsedSeconds) const;
		//false when it would be the same pose again
		bool collectPose(Pose& pose);
		void allocateResults();
		static size_t getBatchCount(size_t itemCount, size_t minItemsPerBatch);
		void runInBatches(JobScheduler* jobs, size_t itemCount, size_t minItemsPerBatch, BatchFunction function);
		static void runBatch(void* batch);
		void convertClips(const Batch& batch);
		void convertDifferences(const Batch& batch);
		void evaluatePoses(const Batch& batch);

		Vector<CAnimator*> m_animators;
		Vector<CSkinningGroup*> m_groups;
		bool m_isSharingEnabled;
		uint64_t m_kindCount; //of all groups
		bool m_isPlaying;
		double m_time;
		double m_timeScale;
		double m_lastUpdateTime; //of the clock
		bool m_wasTimeSet; //since the last update
		double m_playTime; //in seconds of all updates that moved the clock, without the time scale

		double m_updateRateScale;
		size_t m_maxVerticesPerUpdate;
		double m_nextPhase; //of the progress of new poses
		bool m_isUpdating;

		Vector<Pose> m_poses; //by id
		Vector<uint32_t> m_freePoses;
		Vector<uint32_t> m_releasedPoses; //since the last update, or by this one
		Vector<uint32_t> m_unusedPoses; //in the result of the last update
		Vector<AnimatorPoseChange> m_changedAnimators;
		Vector<RootMotion> m_rootMotions;

		Vector<std::unique_ptr<Retargeter>> m_retargeters; //of all skeletons that clips were retargeted between
		Vector<ClipRequest> m_requestedClips;
		Vector<ClipRequest*> m_clipsToConvert;
		Vector<DifferenceRequest> m_requestedDifferences;
		Vector<const DifferenceRequest*> m_differencesToConvert;
		Vector<Pose*> m_waitingPoses; //due, by priority
		size_t m_waitingPoseCount; //after the last update
		size_t m_evaluatedVertexCount;
		Vector<DuePose> m_duePoses;
		size_t m_updateCount; //of the due poses, also the following
		size_t m_matrixCount;
		PoseRecipe m_recipe; //of all due poses
		Vector<RCObjectPtr<BoundClip>> m_snapshotClips; //nobody else may need them anymore
		Vector<PoseUpdate> m_poseUpdates;
		Vector<mat3x4p> m_jointMatrices;

		//per batch, for the largest skeleton that is due. Two poses each
		size_t m_scratchBoneCount;
		Vector<BoneTransform> m_scratchPoses;
		Vector<LayerBone> m_scratchLayers;
		Vector<mat3x4p> m_scratchMatrices;
		Batch m_batches[MAX_BATCHES];
	};
}
