#include <Animation/CAnimationSystem.h>
#include <Animation/CAnimationClip.h>
#include <Animation/CAnimator.h>
#include <Animation/CSkinningGroup.h>
#include <Animation/PoseEvaluation.h>
#include <Common/JobScheduler.h>
#include <Common/Logger.h>
#include <Common/Profiler.h>
#include <algorithm>
#include <assert.h>
#include <utility>

namespace YAPT
{
	namespace
	{
		bool areEqual(const PoseSource& a, const PoseSource& b)
		{
			return a.clip == b.clip && a.snapshot == b.snapshot && a.time == b.time && a.weight == b.weight;
		}

		bool areEqual(const PoseStep& a, const PoseStep& b)
		{
			return a.sourceCount == b.sourceCount && a.mode == b.mode && a.mask == b.mask && a.snapshot == b.snapshot;
		}
	}

	AnimationSystem* createAnimationSystem()
	{
		return new CAnimationSystem();
	}

	CAnimationSystem::CAnimationSystem()
		:m_isSharingEnabled(true),
		m_kindCount(0),
		m_isPlaying(true),
		m_time(0.0),
		m_timeScale(1.0),
		m_lastUpdateTime(0.0),
		m_wasTimeSet(false),
		m_playTime(0.0),
		m_updateRateScale(1.0),
		m_maxVerticesPerUpdate(0),
		m_nextPhase(0.0),
		m_isUpdating(false),
		m_waitingPoseCount(0),
		m_evaluatedVertexCount(0),
		m_updateCount(0),
		m_matrixCount(0),
		m_scratchBoneCount(0)
	{
	}

	CAnimationSystem::~CAnimationSystem()
	{
		//they hold references to the system
		assert(m_animators.empty() && m_groups.empty());
	}

	Animator* CAnimationSystem::createAnimator(Skeleton* skeleton, Skin* const* skins, size_t skinCount, const void* shareKey)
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

		CAnimator* animator = new CAnimator(this, static_cast<CSkeleton*>(skeleton), skins, skinCount, shareKey);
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

		leavePose(*animator);
	}

	SkinningGroup* CAnimationSystem::createSkinningGroup(const SkinningGroupSettings& settings)
	{
		assert(!m_isUpdating);
		assert(settings.updateRate >= 0.f && settings.minUpdateRate >= 0.f && settings.fullRateScreenSize >= 0.f);
		CSkinningGroup* group = new CSkinningGroup(this, settings);
		group->_index = m_groups.size();
		m_groups.push_back(group);
		return group;
	}

	void CAnimationSystem::groupReleased(CSkinningGroup* group)
	{
		assert(!m_isUpdating);
		m_groups[group->_index] = m_groups.back();
		m_groups[group->_index]->_index = group->_index;
		m_groups.pop_back();
	}

	void CAnimationSystem::setSharingEnabled(bool enabled)
	{
		assert(!m_isUpdating);
		if (enabled == m_isSharingEnabled) return;
		m_isSharingEnabled = enabled;
		for (CSkinningGroup* group : m_groups) group->activateAll();
	}

	void CAnimationSystem::setUpdateRateScale(float scale)
	{
		assert(!m_isUpdating && scale > 0.f);
		m_updateRateScale = scale;
	}

	void CAnimationSystem::setMaxVerticesPerUpdate(size_t vertexCount)
	{
		assert(!m_isUpdating);
		m_maxVerticesPerUpdate = vertexCount;
	}

	AnimationStats CAnimationSystem::getStats() const
	{
		AnimationStats stats = { m_animators.size(), 0, 0, m_evaluatedVertexCount, m_waitingPoseCount };
		for (const Pose& pose : m_poses)
		{
			if (pose.animatorCount > 0) ++stats.poseCount;
			if (pose.animatorCount > 1) ++stats.sharedPoseCount;
		}
		return stats;
	}

	void CAnimationSystem::setPlaying(bool playing)
	{
		assert(!m_isUpdating);
		m_isPlaying = playing;
	}

	void CAnimationSystem::setTime(double seconds)
	{
		assert(!m_isUpdating);
		applyGroupRules();
		m_time = seconds;
		m_wasTimeSet = true;
	}

	void CAnimationSystem::step(double seconds)
	{
		assert(!m_isUpdating);
		applyGroupRules();
		m_time += seconds;
		m_wasTimeSet = true;
	}

	void CAnimationSystem::setTimeScale(double scale)
	{
		assert(!m_isUpdating);
		m_timeScale = scale;
	}

	bool CAnimationSystem::setRetargetSettings(Skeleton* source, Skeleton* target, const RetargetSettings& settings)
	{
		assert(!m_isUpdating);
		Retargeter* retargeter = getRetargeter(static_cast<CSkeleton*>(source), static_cast<CSkeleton*>(target));
		if (retargeter == nullptr)
		{
			YAPT_LOG_ERROR("Clips of skeleton %s are not retargeted for %s, they are equal", source->getName(), target->getName());
			return false;
		}

		//what happened until now was with the old settings
		for (CAnimator* animator : m_animators) animator->settleRootMotion();
		if (!retargeter->setSettings(settings)) return false;
		for (CAnimator* animator : m_animators) animator->requestClips();
		return true;
	}

	RetargetReport CAnimationSystem::getRetargetReport(Skeleton* source, Skeleton* target)
	{
		const Retargeter* retargeter = getRetargeter(static_cast<CSkeleton*>(source), static_cast<CSkeleton*>(target));
		return retargeter != nullptr ? retargeter->getReport() : RetargetReport{ 0, nullptr, 0, 0.f, 1.f };
	}

	Retargeter* CAnimationSystem::getRetargeter(CSkeleton* source, CSkeleton* target)
	{
		if (source->isEqual(*target)) return nullptr;
		for (const std::unique_ptr<Retargeter>& retargeter : m_retargeters)
		{
			if (retargeter->isFor(*source, *target)) return retargeter.get();
		}
		m_retargeters.push_back(std::make_unique<Retargeter>(source, target));
		return m_retargeters.back().get();
	}

	BoundClip* CAnimationSystem::requestClip(CAnimationClip* clip, CSkeleton* skeleton)
	{
		const Retargeter* retargeter = getRetargeter(static_cast<CSkeleton*>(clip->getSkeleton()), skeleton);
		BoundClip* samples = clip->getBoundClip(retargeter);
		if (!samples->isReserved())
		{
			m_requestedClips.push_back({ samples, clip, retargeter });
		}
		return samples;
	}

	BoundClip* CAnimationSystem::requestDifference(CAnimationClip* clip, CAnimationClip* reference, float referenceTime, CSkeleton* skeleton)
	{
		BoundClip* clipSamples = requestClip(clip, skeleton);
		BoundClip* referenceSamples = requestClip(reference, skeleton);
		BoundClip* samples = clipSamples->getDifference(*referenceSamples, referenceTime);
		if (!samples->isReserved())
		{
			m_requestedDifferences.push_back({ samples, clipSamples, referenceSamples, referenceTime, skeleton });
		}
		return samples;
	}

	void CAnimationSystem::convertRequestedClips(JobScheduler* jobs)
	{
		m_clipsToConvert.clear();
		for (ClipRequest& request : m_requestedClips)
		{
			//can be in the list more than once
			if (request.samples->isReserved()) continue;
			if (request.retargeter != nullptr)
			{
				request.samples->reserveRetargeted(*request.clip, *request.retargeter);
				request.scratch = request.retargeter->createScratch(*request.clip);
			}
			else
			{
				request.samples->reserve(*request.clip);
			}
			m_clipsToConvert.push_back(&request);
		}
		runInBatches(jobs, m_clipsToConvert.size(), 1, &CAnimationSystem::convertClips);
		m_requestedClips.clear();

		m_differencesToConvert.clear();
		for (const DifferenceRequest& request : m_requestedDifferences)
		{
			if (request.samples->isReserved()) continue;
			request.samples->reserveDifference(*request.clip, *request.skeleton);
			m_differencesToConvert.push_back(&request);
		}
		runInBatches(jobs, m_differencesToConvert.size(), 1, &CAnimationSystem::convertDifferences);
		m_requestedDifferences.clear();
	}

	AnimationUpdateResult CAnimationSystem::update(float timeSinceLastUpdateInSeconds, JobScheduler* jobs)
	{
		YAPT_PROFILE_FUNCTION();
		assert(!m_isUpdating);
		applyGroupRules();
		m_isUpdating = true;

		const double elapsedSeconds = m_isPlaying ? glm::clamp(double(timeSinceLastUpdateInSeconds), 0.0, MAX_TIME_STEP) : 0.0;
		m_time += elapsedSeconds * m_timeScale;
		m_playTime += elapsedSeconds;

		convertRequestedClips(jobs);
		assignPoses();
		updateAnimators();
		collectDuePoses(elapsedSeconds);
		allocateResults();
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

	void CAnimationSystem::applyGroupRules()
	{
		for (CSkinningGroup* group : m_groups) group->applyRules(m_time);
	}

	void CAnimationSystem::assignPoses()
	{
		m_freePoses.append(m_unusedPoses.begin(), m_unusedPoses.end());
		m_unusedPoses.clear();
		m_changedAnimators.clear();

		for (CSkinningGroup* group : m_groups)
		{
			//members that have settled may have been on their way at that time
			if (m_time < m_lastUpdateTime) group->activateAll();
			group->assignPoses(m_time);
		}
		m_lastUpdateTime = m_time;

		for (CAnimator* animator : m_animators)
		{
			if (animator->_pose == INVALID_POSE) showPose(*animator, createPose());
		}
		std::swap(m_unusedPoses, m_releasedPoses);
	}

	uint32_t CAnimationSystem::createPose()
	{
		uint32_t pose = uint32_t(m_poses.size());
		if (m_freePoses.empty())
		{
			m_poses.emplace_back();
		}
		else
		{
			pose = m_freePoses.back();
			m_freePoses.pop_back();
		}
		//the golden ratio spreads any number of poses evenly
		m_poses[pose].progress = m_nextPhase;
		m_nextPhase = glm::fract(m_nextPhase + 0.6180339887498949);
		return pose;
	}

	void CAnimationSystem::showPose(CAnimator& animator, uint32_t pose)
	{
		leavePose(animator);
		animator._pose = pose;
		++m_poses[pose].animatorCount;
		//also when others show it, it may be older than what the animator showed before
		m_poses[pose].needsEvaluation = true;
		m_changedAnimators.push_back({ &animator, pose });
	}

	void CAnimationSystem::leavePose(CAnimator& animator)
	{
		if (animator._pose == INVALID_POSE) return;

		Pose& pose = m_poses[animator._pose];
		if (pose.evaluator == &animator) pose.evaluator = nullptr;
		if (--pose.animatorCount == 0) m_releasedPoses.push_back(animator._pose);
		animator._pose = INVALID_POSE;
	}

	void CAnimationSystem::updateAnimators()
	{
		m_rootMotions.clear();
		for (Pose& pose : m_poses) pose.screenSize = 0.f;
		for (CAnimator* animator : m_animators)
		{
			const GroundMotion movement = animator->takeRootMotion();
			const RootMotion rootMotion = { animator, vec3p(float(movement.x), 0.f, float(movement.z)), float(movement.angle) };
			if (rootMotion.translation != vec3p(0.f) || rootMotion.turn != 0.f)
			{
				m_rootMotions.push_back(rootMotion);
			}
			animator->_baseChange = CAnimator::BaseChange::NONE;

			//all animators that show a pose have the same recipe
			Pose& pose = m_poses[animator->_pose];
			if (pose.evaluator == nullptr) pose.evaluator = animator;
			if (pose.evaluator == animator && animator->_needsEvaluation) pose.needsEvaluation = true;
			animator->_needsEvaluation = false;
			pose.screenSize = glm::max(pose.screenSize, animator->getScreenSize());
		}
	}

	void CAnimationSystem::collectDuePoses(double elapsedSeconds)
	{
		m_duePoses.clear();
		m_recipe.clear();
		m_waitingPoses.clear();
		m_updateCount = 0;
		m_matrixCount = 0;
		m_evaluatedVertexCount = 0;

		const bool isEverythingDue = !m_isPlaying || m_wasTimeSet;
		m_wasTimeSet = false;
		for (Pose& pose : m_poses)
		{
			if (pose.animatorCount == 0) continue;

			const bool canWait = !isEverythingDue && !pose.needsEvaluation && pose.evaluator->getSkinningGroupInternal() != nullptr;
			const bool isPoseDue = isDue(pose, elapsedSeconds);
			if (!canWait || (isPoseDue && m_maxVerticesPerUpdate == 0))
			{
				collectPose(pose);
			}
			else if (isPoseDue)
			{
				m_waitingPoses.push_back(&pose);
			}
		}

		const auto getPriority = [this](const Pose* pose) { return (m_playTime - pose->evaluatedPlayTime) * glm::max(pose->screenSize, MIN_PRIORITY_SIZE); };
		std::sort(m_waitingPoses.begin(), m_waitingPoses.end(), [&](const Pose* a, const Pose* b)
		{
			const double priorityA = getPriority(a);
			const double priorityB = getPriority(b);
			return priorityA != priorityB ? priorityA > priorityB : a < b;
		});
		bool hasEvaluated = false;
		m_waitingPoseCount = m_waitingPoses.size();
		for (Pose* pose : m_waitingPoses)
		{
			if (hasEvaluated && m_evaluatedVertexCount + pose->evaluator->getVertexCount() > m_maxVerticesPerUpdate) break;
			hasEvaluated = collectPose(*pose) || hasEvaluated;
			--m_waitingPoseCount;
		}
	}

	bool CAnimationSystem::isDue(Pose& pose, double elapsedSeconds) const
	{
		const CSkinningGroup* group = pose.evaluator->getSkinningGroupInternal();
		const double rate = group != nullptr ? group->getUpdateRate(pose.screenSize, m_updateRateScale) : 0.0;
		if (rate == 0.0) return true;

		pose.progress += elapsedSeconds * rate;
		return pose.progress >= 1.0;
	}

	bool CAnimationSystem::collectPose(Pose& pose)
	{
		//the rest stays, so that the poses don't move closer together
		pose.progress = glm::fract(pose.progress);
		pose.evaluatedPlayTime = m_playTime;

		CAnimator* animator = pose.evaluator;
		Vector<PoseSource>& sources = m_recipe.sources;
		Vector<PoseStep>& steps = m_recipe.steps;
		const size_t firstSource = sources.size();
		const size_t firstStep = steps.size();
		animator->takeSnapshotRecipe(m_recipe, m_snapshotClips);
		const size_t snapshotSourceCount = sources.size() - firstSource;
		const size_t snapshotStepCount = steps.size() - firstStep;
		animator->appendTo(m_recipe);

		//new snapshots always come with needsEvaluation
		const auto poseSources = sources.begin() + firstSource + snapshotSourceCount;
		const auto poseSteps = steps.begin() + firstStep + snapshotStepCount;
		const auto isEqual = [](const auto& a, const auto& b) { return areEqual(a, b); };
		PoseRecipe& evaluated = pose.evaluatedRecipe;
		if (!pose.needsEvaluation &&
			std::equal(poseSources, sources.end(), evaluated.sources.begin(), evaluated.sources.end(), isEqual) &&
			std::equal(poseSteps, steps.end(), evaluated.steps.begin(), evaluated.steps.end(), isEqual))
		{
			sources.resize(firstSource);
			steps.resize(firstStep);
			return false;
		}

		pose.needsEvaluation = false;
		evaluated.sources.assign(poseSources, sources.end());
		evaluated.steps.assign(poseSteps, steps.end());
		m_duePoses.push_back({ animator, firstSource, firstStep, steps.size() - firstStep, m_updateCount, m_matrixCount });
		m_evaluatedVertexCount += animator->getVertexCount();
		m_updateCount += animator->getSkinCount();
		for (size_t i = 0; i < animator->getSkinCount(); ++i)
		{
			m_matrixCount += animator->getSkinInternal(i).getJointCount();
		}
		return true;
	}

	void CAnimationSystem::allocateResults()
	{
		m_poseUpdates.resize(m_updateCount);
		m_jointMatrices.resize(m_matrixCount);

		size_t maxBoneCount = 0;
		for (const DuePose& due : m_duePoses)
		{
			maxBoneCount = glm::max(maxBoneCount, due.animator->getSkeleton()->getBoneCount());
		}
		size_t batchCount = getBatchCount(m_duePoses.size(), MIN_POSES_PER_BATCH);
		m_scratchBoneCount = maxBoneCount;
		m_scratchPoses.resize(batchCount * maxBoneCount * 2);
		m_scratchLayers.resize(batchCount * maxBoneCount);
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
			ClipRequest& request = *m_clipsToConvert[i];
			if (request.retargeter != nullptr)
			{
				request.samples->convertRetargeted(*request.clip, *request.retargeter, request.scratch);
			}
			else
			{
				request.samples->convert(*request.clip);
			}
		}
	}

	void CAnimationSystem::convertDifferences(const Batch& batch)
	{
		for (size_t i = batch.begin; i < batch.end; ++i)
		{
			const DifferenceRequest& request = *m_differencesToConvert[i];
			request.samples->convertDifference(*request.clip, *request.reference, request.referenceTime);
		}
	}

	void CAnimationSystem::evaluatePoses(const Batch& batch)
	{
		YAPT_PROFILE_SCOPE("Evaluate poses");

		BoneTransform* localPose = m_scratchPoses.data() + batch.index * m_scratchBoneCount * 2;
		const PoseEvaluation::Scratch scratch = { localPose + m_scratchBoneCount, m_scratchLayers.data() + batch.index * m_scratchBoneCount };
		mat3x4p* boneMatrices = m_scratchMatrices.data() + batch.index * m_scratchBoneCount;
		for (size_t i = batch.begin; i < batch.end; ++i)
		{
			const DuePose& due = m_duePoses[i];
			const CSkeleton& skeleton = due.animator->getSkeletonInternal();
			PoseEvaluation::calculateLocalPose(skeleton, m_recipe.sources.data() + due.firstSource, m_recipe.steps.data() + due.firstStep, due.stepCount, scratch, localPose);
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
