#pragma once

#include <Animation/AnimationLayer.h>
#include <Animation/Animator.h>
#include <Animation/SkinningGroup.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace YAPT
{
	class BoundClip;
	class CAnimationSystem;
	class CAnimator;

	//members that can share poses with each other
	struct SkinningKind
	{
		struct Key
		{
			const void* shareKey;
			const BoundClip* clip;
			bool loop;
			double speed; //of all that share
			RootMotionMode rootMotionMode;
			bool withTurning;
			uint32_t rootMotionBone;

			bool operator==(const Key& other) const
			{
				return shareKey == other.shareKey && clip == other.clip && loop == other.loop && speed == other.speed &&
					rootMotionMode == other.rootMotionMode && withTurning == other.withTurning && rootMotionBone == other.rootMotionBone;
			}
		};

		uint64_t id;
		Key key;
		double length;
		uint32_t bucketCount;
		bool isSharing;
		Vector<CAnimator*> members;
		size_t countedMembers; //without the ones that show another layer
	};

	//what the group knows about one of its animators
	struct SkinningGroupMember
	{
		static constexpr size_t NOT_IN_LIST = size_t(-1);

		SkinningKind* kind = nullptr; //nullptr: always has a pose of its own
		size_t indexInGroup = NOT_IN_LIST;
		size_t indexInKind = NOT_IN_LIST;
		size_t indexInActive = NOT_IN_LIST;
		bool hasChanged = false;
		bool isCounted = false;
		bool needsExtraPose = false;
		bool isSharing = false; //shows the pose of the key
		PoseKey key;
	};

	/**
		Decides which members share a pose, on the thread of the system. applyRules handles what changed since the last call, at the current time of the clock.
		What a member shows then only depends on the clock, assignPoses gives it the pose for that. Both only look at active members: the ones that changed,
		fade, or are on the way to a bucket.
	*/
	class CSkinningGroup final : public SkinningGroup
	{
	public:
		CSkinningGroup(CAnimationSystem* system, const SkinningGroupSettings& settings);

		virtual const SkinningGroupSettings& getSettings() const final { return m_settings; }
		virtual size_t getMemberCount() const final { return m_members.size(); }

		CAnimationSystem* getSystem() const { return m_system.get(); }
		//poses per second, 0: in every update
		double getUpdateRate(float screenSize, double scale) const;
		void addMember(CAnimator& animator);
		void removeMember(CAnimator& animator);
		//something other than its base motion changed
		void activate(CAnimator& animator);
		//its base motion changed
		void memberChanged(CAnimator& animator);
		void activateAll();

		void applyRules(double clock);
		void assignPoses(double clock);

		//owned by the system
		size_t _index;

	protected:
		virtual ~CSkinningGroup() {}
		virtual void allReferencesReleased() final;

	private:
		struct PoseKeyHash
		{
			size_t operator()(const PoseKey& key) const;
		};

		void updateKind(CAnimator& animator, double clock);
		void leaveKind(CAnimator& animator);
		SkinningKind* getKind(const SkinningKind::Key& key, double length);
		void updateCount(CAnimator& animator, double clock);
		void countExtraPoses();
		void followBucket(CAnimator& animator, double clock);
		void setSharedPose(CAnimator& animator, const PoseKey& key);
		void stopSharing(CAnimator& animator);

		RCObjectPtr<CAnimationSystem> m_system;
		SkinningGroupSettings m_settings;
		Vector<CAnimator*> m_members;
		Vector<CAnimator*> m_active;
		bool m_needsRules;

		Vector<std::unique_ptr<SkinningKind>> m_kinds;
		std::unordered_map<PoseKey, uint32_t, PoseKeyHash> m_sharedPoses;

		//while the rules run: poses for fades and for reaching a bucket
		size_t m_extraPoseCount;
		std::unordered_set<PoseKey, PoseKeyHash> m_fades; //one pose each
	};
}
