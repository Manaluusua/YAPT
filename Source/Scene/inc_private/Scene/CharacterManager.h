#pragma once

#include <Animation/AnimationSystem.h>
#include <Common/JobSystem.h>
#include <Common/RCObject.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <Renderer/PoseSlot.h>
#include <Scene/CCharacterDefinition.h>
#include <deque>
#include <unordered_map>

namespace YAPT
{
	class Camera;
	class CCharacterObject;
	class Renderer;
	class RenderVariableFloat;
	class RenderVariableInt;
	class RenderVariableOptions;

	/**
		Runs the animation and puts every pose into pose slots, one per skin, that the characters with this pose show.
		Shared by the scene and its characters, either can go first.
	*/
	class CharacterManager final : public RCObject
	{
	public:
		CharacterManager(Renderer* renderer);

		AnimationSystem* getAnimationSystem() const { return m_animations.get(); }

		//the caller owns one reference to the animator
		Animator* addCharacter(CCharacterObject* character);
		void removeCharacter(CCharacterObject* character);

		void update(float timeSinceLastFrameInSeconds, const Camera& camera);

	protected:
		virtual ~CharacterManager() {}

	private:
		static constexpr size_t MAX_UPLOAD_JOBS = 32;
		static constexpr size_t MIN_POSES_PER_UPLOAD_JOB = 64;
		static constexpr double UNUSED_SLOT_LIFETIME_IN_SECONDS = 2.0;

		struct Pose
		{
			RCObjectPtr<CCharacterDefinition> definition;
			Vector<RCObjectPtr<PoseSlot>> slots; //one per skin, null when the renderer couldn't create it
			AABB bounds; //in the space of the character
		};

		struct Character
		{
			static constexpr uint32_t NO_POSE = uint32_t(-1);

			CCharacterObject* object;
			uint32_t pose;
		};

		struct UnusedPose
		{
			Pose pose;
			double unusedSince;
		};

		struct UploadJob
		{
			CharacterManager* manager;
			const PoseUpdate* updates;
			size_t updateCount;
		};

		void startJobSystem();
		//for the update rates
		void updateScreenSizes(const Camera& camera);
		static void moveCharacter(CCharacterObject* character, const RootMotion& motion);
		void releasePose(uint32_t id);
		Pose takeUnusedPose(CCharacterDefinition* definition);
		void createSlots(Pose& pose);
		void uploadPoses(const PoseUpdate* updates, size_t updateCount);
		static void runUploadJob(void* job);
		void releaseOldSlots();
		void logStats(const AnimationUpdateResult& result, double milliseconds);

		Renderer* m_renderer;
		RenderVariableOptions* m_playback;
		RenderVariableFloat* m_timeScale;
		RenderVariableFloat* m_updateRateScale;
		RenderVariableInt* m_maxVerticesPerFrame;
		RenderVariableOptions* m_disableSharing;
		RenderVariableOptions* m_logStats;
		RCObjectPtr<AnimationSystem> m_animations;
		//not the renderer's, that one belongs to the render thread while it runs. Has no threads until there is a character
		JobSystem m_jobs;
		bool m_isJobSystemRunning;
		UploadJob m_uploadJobs[MAX_UPLOAD_JOBS];

		std::unordered_map<Animator*, Character> m_characters;
		Vector<Pose> m_poses; //by pose id
		//slots to use again, creating one also creates mesh entries and BLASes. The oldest are at the front
		std::unordered_map<CCharacterDefinition*, std::deque<UnusedPose>> m_unusedPoses;

		double m_time; //also moves while the animation is stopped
		double m_lastStatsTime;
		size_t m_statsFrameCount;
		size_t m_statsPoseCount;
		size_t m_statsMaxVertexCount; //of a frame
		size_t m_statsMaxWaitingPoseCount;
		double m_statsMilliseconds;
	};
}
