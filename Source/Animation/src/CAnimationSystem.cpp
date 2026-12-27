#include <Animation/CAnimationSystem.h>
#include <Animation/CAnimationClip.h>
#include <Animation/CAnimator.h>
#include <Animation/PoseEvaluation.h>
#include <Common/JobScheduler.h>
#include <Common/Logger.h>
#include <Common/Profiler.h>
#include <algorithm>
#include <assert.h>

namespace YAPT
{
	namespace
	{
		bool areEqual(const PoseSource& a, const PoseSource& b)
		{
			return a.pose == b.pose && a.clip == b.clip && a.time == b.time && a.weight == b.weight;
		}
	}

	AnimationSystem* createAnimationSystem()
	{
		return new CAnimationSystem();
	}

	CAnimationSystem::CAnimationSystem()
		:m_isPlaying(true),
		m_time(0.0),
		m_timeScale(1.0),
		m_isUpdating(false),
		m_poseCount(0),
		m_scratchBoneCount(0)
	{
	}

	CAnimationSystem::~CAnimationSystem()
	{
		//they hold references to the system
		assert(m_animators.empty());
	}

	Animator* CAnimationSystem::createAnimator(Skeleton* skeleton, Skin* const* skins, size_t skinCount)
	{
		assert(!m_isUpdating);
		for (size_t i = 0; i < skinCount; ++i)
		{
			if (skins[i]->getSkeleton() != skeleton)
			{
				YAPT_LOG_ERROR("Skin %zu of an animator is not made for its skeleton %s", i, skeleton->getName());
				return nullptr;
			}
		}

		CAnimator* animator = new CAnimator(this, static_cast<CSkeleton*>(skeleton), skins, skinCount);
		animator->_index = m_animators.size();
		m_animators.push_back(animator);
		return animator;
	}

	void CAnimationSystem::animatorReleased(CAnimator* animator)
	{
		assert(!m_isUpdating);
		m_animators[animator->_index] = m_animators.back();
		m_animators[animator->_index]->_index = animator->_index;
		m_animators.pop_back();

		if (animator->_pose != INVALID_POSE)
		{
			m_releasedPoses.push_back(animator->_pose);
		}
	}

	void CAnimationSystem::setPlaying(bool playing)
	{
		assert(!m_isUpdating);
		m_isPlaying = playing;
	}

	void CAnimationSystem::setTime(double seconds)
	{
		assert(!m_isUpdating);
		m_time = seconds;
	}

	void CAnimationSystem::step(double seconds)
	{
		assert(!m_isUpdating);
		m_time += seconds;
	}

	void CAnimationSystem::setTimeScale(double scale)
	{
		assert(!m_isUpdating);
		m_timeScale = scale;
	}

	void CAnimationSystem::requestClip(CAnimationClip* clip)
	{
		if (!clip->getBoundClip().isReserved())
		{
			m_requestedClips.push_back(clip);
		}
	}

	void CAnimationSystem::convertRequestedClips(JobScheduler* jobs)
	{
		m_clipsToConvert.clear();
		for (const RCObjectPtr<CAnimationClip>& clip : m_requestedClips)
		{
			//can be in the list more than once
			if (clip->getBoundClip().isReserved()) continue;
			clip->getBoundClip().reserve(*clip);
			m_clipsToConvert.push_back(clip.get());
		}
		runInBatches(jobs, m_clipsToConvert.size(), 1, &CAnimationSystem::convertClips);
		m_requestedClips.clear();
	}

	AnimationUpdateResult CAnimationSystem::update(float timeSinceLastUpdateInSeconds, JobScheduler* jobs)
	{
		YAPT_PROFILE_FUNCTION();
		assert(!m_isUpdating);
		m_isUpdating = true;

		if (m_isPlaying)
		{
			m_time += glm::clamp(double(timeSinceLastUpdateInSeconds), 0.0, MAX_TIME_STEP) * m_timeScale;
		}

		convertRequestedClips(jobs);
		assignPoses();
		collectDuePoses();
		runInBatches(jobs, m_duePoses.size(), MIN_POSES_PER_BATCH, &CAnimationSystem::evaluatePoses);
		m_snapshotClips.clear();

		m_isUpdating = false;

		AnimationUpdateResult result;
		result.poses = m_poseUpdates.data();
		result.poseCount = m_poseUpdates.size();
		result.changedAnimators = m_changedAnimators.data();
		result.changedAnimatorCount = m_changedAnimators.size();
		result.unusedPoses = m_unusedPoses.data();
		result.unusedPoseCount = m_unusedPoses.size();
		result.rootMotions = m_rootMotions.data();
		result.rootMotionCount = m_rootMotions.size();
		return result;
	}

	void CAnimationSystem::assignPoses()
	{
		m_freePoses.insert(m_freePoses.end(), m_unusedPoses.begin(), m_unusedPoses.end());
		m_unusedPoses.swap(m_releasedPoses);
		m_releasedPoses.clear();

		m_changedAnimators.clear();
		for (CAnimator* animator : m_animators)
		{
			if (animator->_pose != INVALID_POSE) continue;

			if (m_freePoses.empty())
			{
				animator->_pose = m_poseCount++;
			}
			else
			{
				animator->_pose = m_freePoses.back();
				m_freePoses.pop_back();
			}
			m_changedAnimators.push_back({ animator, animator->_pose });
		}
	}

	void CAnimationSystem::collectDuePoses()
	{
		m_rootMotions.clear();
		m_duePoses.clear();
		m_sources.clear();
		size_t updateCount = 0;
		size_t matrixCount = 0;
		size_t maxBoneCount = 0;
		for (CAnimator* animator : m_animators)
		{
			const GroundMotion movement = animator->takeRootMotion();
			const RootMotion rootMotion = { animator, vec3p(float(movement.x), 0.f, float(movement.z)), float(movement.angle) };
			if (rootMotion.translation != vec3p(0.f) || rootMotion.turn != 0.f)
			{
				m_rootMotions.push_back(rootMotion);
			}

			const size_t firstSnapshotSource = m_sources.size();
			animator->takeSnapshotSources(m_sources, m_snapshotClips);
			const size_t firstSource = m_sources.size();
			animator->appendSources(m_sources);
			std::vector<PoseSource>& evaluated = animator->_evaluatedSources;
			if (!animator->_needsEvaluation && std::equal(m_sources.begin() + firstSource, m_sources.end(), evaluated.begin(), evaluated.end(), areEqual))
			{
				m_sources.resize(firstSnapshotSource);
				continue;
			}

			animator->_needsEvaluation = false;
			evaluated.assign(m_sources.begin() + firstSource, m_sources.end());
			m_duePoses.push_back({ animator, firstSnapshotSource, firstSource, m_sources.size(), updateCount, matrixCount });
			maxBoneCount = glm::max(maxBoneCount, animator->getSkeleton()->getBoneCount());
			updateCount += animator->getSkinCount();
			for (size_t i = 0; i < animator->getSkinCount(); ++i)
			{
				matrixCount += animator->getSkinInternal(i).getJointCount();
			}
		}

		m_poseUpdates.resize(updateCount);
		m_jointMatrices.resize(matrixCount);

		size_t batchCount = getBatchCount(m_duePoses.size(), MIN_POSES_PER_BATCH);
		m_scratchBoneCount = maxBoneCount;
		m_scratchPoses.resize(batchCount * maxBoneCount * 2);
		m_scratchMatrices.resize(batchCount * maxBoneCount);
	}

	size_t CAnimationSystem::getBatchCount(size_t itemCount, size_t minItemsPerBatch)
	{
		return glm::clamp(itemCount / minItemsPerBatch, size_t(1), MAX_BATCHES);
	}

	void CAnimationSystem::runInBatches(JobScheduler* jobs, size_t itemCount, size_t minItemsPerBatch, BatchFunction function)
	{
		if (itemCount == 0) return;

		size_t batchCount = getBatchCount(itemCount, minItemsPerBatch);
		for (size_t i = 0; i < batchCount; ++i)
		{
			m_batches[i] = { this, function, i, itemCount * i / batchCount, itemCount * (i + 1) / batchCount };
		}
		if (batchCount == 1 || jobs == nullptr)
		{
			for (size_t i = 0; i < batchCount; ++i)
			{
				runBatch(&m_batches[i]);
			}
			return;
		}

		JobHandle handles[MAX_BATCHES];
		for (size_t i = 0; i < batchCount; ++i)
		{
			handles[i] = jobs->submit(runBatch, &m_batches[i]);
		}
		for (size_t i = 0; i < batchCount; ++i)
		{
			jobs->wait(handles[i]);
		}
	}

	void CAnimationSystem::runBatch(void* batchPtr)
	{
		const Batch& batch = *static_cast<const Batch*>(batchPtr);
		(batch.system->*batch.function)(batch);
	}

	void CAnimationSystem::convertClips(const Batch& batch)
	{
		for (size_t i = batch.begin; i < batch.end; ++i)
		{
			m_clipsToConvert[i]->getBoundClip().convert(*m_clipsToConvert[i]);
		}
	}

	void CAnimationSystem::evaluatePoses(const Batch& batch)
	{
		YAPT_PROFILE_SCOPE("Evaluate poses");

		BoneTransform* localPose = m_scratchPoses.data() + batch.index * m_scratchBoneCount * 2;
		BoneTransform* scratch = localPose + m_scratchBoneCount;
		mat3x4p* boneMatrices = m_scratchMatrices.data() + batch.index * m_scratchBoneCount;
		for (size_t i = batch.begin; i < batch.end; ++i)
		{
			const DuePose& due = m_duePoses[i];
			const CSkeleton& skeleton = due.animator->getSkeletonInternal();
			if (due.firstSnapshotSource != due.firstSource)
			{
				PoseEvaluation::calculateLocalPose(skeleton, m_sources.data() + due.firstSnapshotSource, due.firstSource - due.firstSnapshotSource, scratch, localPose);
				std::copy(localPose, localPose + skeleton.getBoneCount(), due.animator->getSnapshot());
			}
			PoseEvaluation::calculateLocalPose(skeleton, m_sources.data() + due.firstSource, due.endSource - due.firstSource, scratch, localPose);
			PoseEvaluation::calculateBoneMatrices(skeleton, localPose, boneMatrices);

			mat3x4p* jointMatrices = m_jointMatrices.data() + due.firstMatrix;
			for (size_t k = 0; k < due.animator->getSkinCount(); ++k)
			{
				const CSkin& skin = due.animator->getSkinInternal(k);
				PoseEvaluation::calculateJointMatrices(skin, boneMatrices, jointMatrices);

				PoseUpdate& update = m_poseUpdates[due.firstUpdate + k];
				update.pose = due.animator->_pose;
				update.skinIndex = uint32_t(k);
				update.jointMatrices = jointMatrices;
				update.jointCount = skin.getJointCount();
				update.bounds = PoseEvaluation::calculateBounds(skin, jointMatrices);
				jointMatrices += skin.getJointCount();
			}
		}
	}
}
