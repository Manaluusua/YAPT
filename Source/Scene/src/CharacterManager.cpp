#include <Scene/CharacterManager.h>
#include <Scene/CCharacterObject.h>
#include <Animation/SkinningGroup.h>
#include <Common/Logger.h>
#include <Common/Profiler.h>
#include <Renderer/Renderer.h>
#include <Scene/Camera.h>
#include <algorithm>
#include <assert.h>
#include <chrono>
#include <iterator>
#include <thread>

namespace YAPT
{
	namespace
	{
		constexpr uint32_t PLAYBACK_PLAYING = 0;
		constexpr float MAX_TIME_SCALE = 4.f;
		constexpr float MIN_UPDATE_RATE_SCALE = 0.1f;
		constexpr float MAX_UPDATE_RATE_SCALE = 4.f;
		constexpr int32_t MAX_VERTEX_LIMIT = 100000000;
		constexpr size_t MAX_WORKER_THREADS = 8;
		constexpr double STATS_INTERVAL_IN_SECONDS = 1.0;

		//The diameter of a sphere relative to the height of the screen, 0 outside of the view. The center is in view space
		float getScreenSize(const Camera& camera, const vec3& center, float radius)
		{
			const float depth = -center.z;
			if (depth + radius < camera.getNearPlane() || depth - radius > camera.getFarPlance()) return 0.f;

			const bool isPerspective = camera.getProjectionType() == Camera::PERSPECTIVE;
			const mat4& projection = camera.getProjectionMatrix();
			const vec2 scale(glm::abs(projection[0][0]), glm::abs(projection[1][1]));
			const float width = isPerspective ? depth : 1.f;
			for (int axis = 0; axis < 2; ++axis)
			{
				const float slope = isPerspective ? 1.f : 0.f;
				if (glm::abs(center[axis]) * scale[axis] - width > radius * glm::length(vec2(scale[axis], slope))) return 0.f;
			}
			return isPerspective && depth <= radius ? 1.f : radius * scale.y / width;
		}
	}

	CharacterManager::CharacterManager(Renderer* renderer)
		:m_renderer(renderer),
		m_animations(createAnimationSystem()),
		m_isJobSystemRunning(false),
		m_time(0.0),
		m_lastStatsTime(0.0),
		m_statsFrameCount(0),
		m_statsPoseCount(0),
		m_statsMaxVertexCount(0),
		m_statsMaxWaitingPoseCount(0),
		m_statsMilliseconds(0.0)
	{
		m_animations->Release();

		const char* playbackOptions[] = { "Playing", "Stopped" };
		m_playback = renderer->registerOptionsVariable("Animation.Playback", PLAYBACK_PLAYING, playbackOptions, countOf(playbackOptions))->as<RenderVariableOptions>();
		const float timeScale = 1.f;
		const float minTimeScale = 0.f;
		m_timeScale = renderer->registerFloatVariable("Animation.TimeScale", 1, &timeScale, &minTimeScale, &MAX_TIME_SCALE)->as<RenderVariableFloat>();
		const float updateRateScale = 1.f;
		m_updateRateScale = renderer->registerFloatVariable("Animation.UpdateRateScale", 1, &updateRateScale, &MIN_UPDATE_RATE_SCALE, &MAX_UPDATE_RATE_SCALE)->as<RenderVariableFloat>();
		const int32_t noLimit = 0;
		m_maxVerticesPerFrame = renderer->registerIntVariable("Animation.MaxSkinnedVerticesPerFrame", 1, &noLimit, &noLimit, &MAX_VERTEX_LIMIT)->as<RenderVariableInt>();
		const char* offOn[] = { "OFF", "ON" };
		m_disableSharing = renderer->registerOptionsVariable("_DEBUG.Animation.DisableSharing", 0, offOn, countOf(offOn))->as<RenderVariableOptions>();
		m_logStats = renderer->registerOptionsVariable("_DEBUG.Animation.LogStats", 0, offOn, countOf(offOn))->as<RenderVariableOptions>();
	}

	Animator* CharacterManager::addCharacter(CCharacterObject* character)
	{
		startJobSystem();

		const CharacterDefinition* definition = character->getDefinition();
		Vector<Skin*> skins(definition->getSkinCount());
		for (size_t i = 0; i < skins.size(); ++i)
		{
			skins[i] = definition->getSkin(i);
		}
		Animator* animator = m_animations->createAnimator(definition->getSkeleton(), skins.data(), skins.size(), definition);
		m_characters[animator] = { character, Character::NO_POSE };
		return animator;
	}

	void CharacterManager::removeCharacter(CCharacterObject* character)
	{
		m_characters.erase(character->getAnimator());
	}

	void CharacterManager::startJobSystem()
	{
		if (m_isJobSystemRunning) return;

		size_t threadCount = std::clamp(size_t(std::thread::hardware_concurrency()) / 2, size_t(1), MAX_WORKER_THREADS);
		m_jobs.init(AnimationSystem::MAX_JOBS_PER_UPDATE + MAX_UPLOAD_JOBS, 0, threadCount);
		m_isJobSystemRunning = true;
	}

	void CharacterManager::updateScreenSizes(const Camera& camera)
	{
		YAPT_PROFILE_FUNCTION();
		const mat4 view = camera.getViewMatrix();
		for (const auto& [animator, character] : m_characters)
		{
			const SkinningGroup* group = animator->getSkinningGroup();
			if (group == nullptr || character.pose == Character::NO_POSE) continue;
			if (group->getSettings().minUpdateRate == 0.f && m_maxVerticesPerFrame->get()[0] == 0) continue;

			AABB& bounds = m_poses[character.pose].bounds;
			const mat4 toView = view * character.object->getTransform().getMatrixWS();
			const float scale = glm::sqrt(glm::max(glm::dot(vec3(toView[0]), vec3(toView[0])), glm::max(glm::dot(vec3(toView[1]), vec3(toView[1])), glm::dot(vec3(toView[2]), vec3(toView[2])))));
			animator->setScreenSize(getScreenSize(camera, vec3(toView * vec4(bounds.center(), 1.f)), bounds.radius() * scale));
		}
	}

	void CharacterManager::update(float timeSinceLastFrameInSeconds, const Camera& camera)
	{
		YAPT_PROFILE_FUNCTION();
		const auto start = std::chrono::steady_clock::now();
		m_time += timeSinceLastFrameInSeconds;

		if (m_isJobSystemRunning)
		{
			m_jobs.reset();
		}
		m_animations->setPlaying(m_playback->get() == PLAYBACK_PLAYING);
		m_animations->setTimeScale(m_timeScale->get()[0]);
		m_animations->setSharingEnabled(m_disableSharing->get() == 0);
		m_animations->setUpdateRateScale(m_updateRateScale->get()[0]);
		m_animations->setMaxVerticesPerUpdate(size_t(m_maxVerticesPerFrame->get()[0]));
		updateScreenSizes(camera);
		const AnimationUpdateResult result = m_animations->update(timeSinceLastFrameInSeconds, &m_jobs);

		for (size_t i = 0; i < result.unusedPoseCount; ++i)
		{
			releasePose(result.unusedPoses[i]);
		}
		for (size_t i = 0; i < result.changedAnimatorCount; ++i)
		{
			const AnimatorPoseChange& change = result.changedAnimators[i];
			Character& character = m_characters.at(change.animator);
			character.pose = change.pose;
			if (m_poses.size() <= change.pose)
			{
				m_poses.resize(change.pose + 1);
			}
			Pose& pose = m_poses[change.pose];
			if (pose.definition.get() == nullptr)
			{
				pose = takeUnusedPose(character.object->getDefinitionInternal());
			}
			character.object->setPoseSlots(pose.slots);
		}
		for (size_t i = 0; i < result.rootMotionCount; ++i)
		{
			moveCharacter(m_characters.at(result.rootMotions[i].animator).object, result.rootMotions[i]);
		}
		for (size_t i = 0; i < result.poseCount; ++i)
		{
			AABB& bounds = m_poses[result.poses[i].pose].bounds;
			if (result.poses[i].skinIndex == 0) bounds = AABB::createEmpty();
			bounds.encapsulate(result.poses[i].bounds);
		}
		uploadPoses(result.poses, result.poseCount);
		releaseOldSlots();

		logStats(result, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	}

	void CharacterManager::moveCharacter(CCharacterObject* character, const RootMotion& motion)
	{
		Transform& transform = character->getTransform();
		transform.setTranslation(transform.getTranslation() + transform.getOrientation() * (transform.getScale() * vec3(motion.translation)));
		if (motion.turn != 0.f)
		{
			transform.setOrientation(glm::normalize(transform.getOrientation() * glm::angleAxis(motion.turn, s_worldUp)));
		}
	}

	void CharacterManager::releasePose(uint32_t id)
	{
		//without a definition when it was never shown
		if (id >= m_poses.size() || m_poses[id].definition.get() == nullptr) return;

		CCharacterDefinition* definition = m_poses[id].definition.get();
		m_unusedPoses[definition].push_back({ m_poses[id], m_time });
		m_poses[id] = Pose();
	}

	CharacterManager::Pose CharacterManager::takeUnusedPose(CCharacterDefinition* definition)
	{
		auto unused = m_unusedPoses.find(definition);
		if (unused != m_unusedPoses.end())
		{
			Pose pose = unused->second.back().pose;
			unused->second.pop_back();
			if (unused->second.empty())
			{
				m_unusedPoses.erase(unused);
			}
			return pose;
		}

		Pose pose;
		pose.definition = definition;
		createSlots(pose);
		return pose;
	}

	void CharacterManager::createSlots(Pose& pose)
	{
		pose.slots.resize(pose.definition->getSkinCount());
		for (size_t i = 0; i < pose.slots.size(); ++i)
		{
			const Vector<Mesh*>& meshes = pose.definition->getMeshesOfSkin(i);
			PoseSlot* slot = m_renderer->createPoseSlot(meshes.data(), meshes.size(), pose.definition->getSkin(i)->getJointCount());
			if (slot != nullptr)
			{
				pose.slots[i] = slot;
				slot->Release();
			}
		}
	}

	void CharacterManager::uploadPoses(const PoseUpdate* updates, size_t updateCount)
	{
		if (updateCount == 0) return;

		size_t jobCount = std::clamp(updateCount / MIN_POSES_PER_UPLOAD_JOB, size_t(1), MAX_UPLOAD_JOBS);
		for (size_t i = 0; i < jobCount; ++i)
		{
			size_t begin = updateCount * i / jobCount;
			m_uploadJobs[i] = { this, updates + begin, updateCount * (i + 1) / jobCount - begin };
		}
		if (jobCount == 1)
		{
			runUploadJob(&m_uploadJobs[0]);
			return;
		}

		JobHandle handles[MAX_UPLOAD_JOBS];
		for (size_t i = 0; i < jobCount; ++i)
		{
			handles[i] = m_jobs.submit(runUploadJob, &m_uploadJobs[i]);
		}
		for (size_t i = 0; i < jobCount; ++i)
		{
			m_jobs.wait(handles[i]);
		}
	}

	void CharacterManager::runUploadJob(void* jobPtr)
	{
		YAPT_PROFILE_SCOPE("Upload poses");
		const UploadJob& job = *static_cast<const UploadJob*>(jobPtr);
		for (size_t i = 0; i < job.updateCount; ++i)
		{
			const PoseUpdate& update = job.updates[i];
			PoseSlot* slot = job.manager->m_poses[update.pose].slots[update.skinIndex].get();
			if (slot != nullptr)
			{
				slot->setPose(update.jointMatrices, update.jointCount, update.bounds);
			}
		}
	}

	void CharacterManager::releaseOldSlots()
	{
		for (auto unused = m_unusedPoses.begin(); unused != m_unusedPoses.end();)
		{
			std::deque<UnusedPose>& poses = unused->second;
			while (!poses.empty() && m_time - poses.front().unusedSince > UNUSED_SLOT_LIFETIME_IN_SECONDS)
			{
				poses.pop_front();
			}
			unused = poses.empty() ? m_unusedPoses.erase(unused) : std::next(unused);
		}
	}

	void CharacterManager::logStats(const AnimationUpdateResult& result, double milliseconds)
	{
		if (m_logStats->get() == 0) return;

		++m_statsFrameCount;
		m_statsPoseCount += std::count_if(result.poses, result.poses + result.poseCount, [](const PoseUpdate& update) { return update.skinIndex == 0; });
		m_statsMilliseconds += milliseconds;
		const AnimationStats stats = m_animations->getStats();
		m_statsMaxVertexCount = std::max(m_statsMaxVertexCount, stats.evaluatedVertexCount);
		m_statsMaxWaitingPoseCount = std::max(m_statsMaxWaitingPoseCount, stats.waitingPoseCount);
		if (m_time - m_lastStatsTime < STATS_INTERVAL_IN_SECONDS) return;

		size_t unusedPoseCount = 0;
		for (const auto& unused : m_unusedPoses)
		{
			unusedPoseCount += unused.second.size();
		}
		YAPT_LOG_DEBUG("Animation: %zu characters with %zu poses, %zu of them shared, clock at %.2f s. %zu poses evaluated in %zu frames, %.3f ms per frame. At most %zu vertices in a frame, %zu poses had to wait. The slots of %zu poses are unused",
			stats.animatorCount, stats.poseCount, stats.sharedPoseCount, m_animations->getTime(), m_statsPoseCount, m_statsFrameCount, m_statsMilliseconds / double(m_statsFrameCount),
			m_statsMaxVertexCount, m_statsMaxWaitingPoseCount, unusedPoseCount);
		m_lastStatsTime = m_time;
		m_statsFrameCount = 0;
		m_statsPoseCount = 0;
		m_statsMaxVertexCount = 0;
		m_statsMaxWaitingPoseCount = 0;
		m_statsMilliseconds = 0.0;
	}
}
