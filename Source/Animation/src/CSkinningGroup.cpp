#include <Animation/CSkinningGroup.h>
#include <Animation/BoundClip.h>
#include <Animation/CAnimationSystem.h>
#include <Animation/CAnimator.h>
#include <assert.h>
#include <functional>
#include <utility>

namespace YAPT
{
	namespace
	{
		constexpr double MAX_BUCKETS_PER_SECOND = 60.0; //of playback
		constexpr double CATCH_UP_SPEED = 0.1; //relative to the one of the bucket
		constexpr double SAME_TIME = 1e-6; //in seconds of the clip
		constexpr double EVERY_UPDATE = 60.0; //what that counts as when the rate is reduced

		void addToList(Vector<CAnimator*>& list, CAnimator& animator, size_t SkinningGroupMember::* index)
		{
			animator._member.*index = list.size();
			list.push_back(&animator);
		}

		void removeFromList(Vector<CAnimator*>& list, CAnimator& animator, size_t SkinningGroupMember::* index)
		{
			const size_t position = animator._member.*index;
			assert(list[position] == &animator);
			list[position] = list.back();
			list[position]->_member.*index = position;
			list.pop_back();
			animator._member.*index = SkinningGroupMember::NOT_IN_LIST;
		}

		//speeds in steps of 1 + tolerance
		double getCommonSpeed(double speed, double tolerance)
		{
			if (tolerance <= 0.0) return speed;
			const double step = glm::log(1.0 + tolerance);
			return glm::sign(speed) * glm::exp(glm::round(glm::log(glm::abs(speed)) / step) * step);
		}

		BucketTime getNearestBucket(const SkinningKind& kind, double position, double clock, bool mayBegin)
		{
			const double speed = kind.key.speed;
			BucketTime time;
			time.bucket.kind = kind.id;
			time.speed = speed;
			if (kind.length == 0.0) return time;

			const double spacing = kind.length / kind.bucketCount;
			if (kind.key.loop)
			{
				const int64_t index = int64_t(glm::round((position - clock * speed) / spacing)) % int64_t(kind.bucketCount);
				time.bucket.index = index < 0 ? index + kind.bucketCount : index;
				time.startPosition = double(time.bucket.index) * spacing;
				return time;
			}

			//evenly spaced times at which the clip begins
			const double interval = spacing / glm::abs(speed);
			time.startPosition = speed > 0.0 ? 0.0 : kind.length;
			const double begin = (clock - (position - time.startPosition) / speed) / interval;
			const bool hasEnded = position == kind.length - time.startPosition;
			time.bucket.index = int64_t(hasEnded ? glm::floor(begin) : mayBegin ? glm::ceil(begin - SAME_TIME) : glm::round(begin));
			time.startClock = double(time.bucket.index) * interval;
			return time;
		}
	}

	size_t CSkinningGroup::PoseKeyHash::operator()(const PoseKey& key) const
	{
		size_t hash = 0;
		auto combine = [&](size_t value) { hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2); };
		for (const Bucket& bucket : { key.from, key.to })
		{
			combine(std::hash<uint64_t>()(bucket.kind));
			combine(std::hash<int64_t>()(bucket.index));
		}
		combine(std::hash<double>()(key.fadeStart));
		combine(std::hash<double>()(key.fadeDuration));
		return hash;
	}

	CSkinningGroup::CSkinningGroup(CAnimationSystem* system, const SkinningGroupSettings& settings)
		:_index(0),
		m_system(system),
		m_settings(settings),
		m_needsRules(false),
		m_extraPoseCount(0)
	{
	}

	void CSkinningGroup::allReferencesReleased()
	{
		assert(m_members.empty());
		m_system->groupReleased(this);
		RCObject::allReferencesReleased();
	}

	double CSkinningGroup::getUpdateRate(float screenSize, double scale) const
	{
		const bool isReduced = m_settings.minUpdateRate > 0.f && screenSize < m_settings.fullRateScreenSize;
		if (m_settings.updateRate == 0.f && !isReduced && scale >= 1.0) return 0.0;

		double rate = m_settings.updateRate > 0.f ? m_settings.updateRate : EVERY_UPDATE;
		if (isReduced)
		{
			rate = glm::mix(glm::min(double(m_settings.minUpdateRate), rate), rate, double(screenSize / m_settings.fullRateScreenSize));
		}
		return rate * scale;
	}

	void CSkinningGroup::addMember(CAnimator& animator)
	{
		animator._member = SkinningGroupMember();
		addToList(m_members, animator, &SkinningGroupMember::indexInGroup);
		memberChanged(animator);
	}

	void CSkinningGroup::removeMember(CAnimator& animator)
	{
		stopSharing(animator);
		leaveKind(animator);
		if (animator._member.indexInActive != SkinningGroupMember::NOT_IN_LIST)
		{
			removeFromList(m_active, animator, &SkinningGroupMember::indexInActive);
		}
		removeFromList(m_members, animator, &SkinningGroupMember::indexInGroup);
	}

	void CSkinningGroup::activate(CAnimator& animator)
	{
		if (animator._member.indexInActive == SkinningGroupMember::NOT_IN_LIST)
		{
			addToList(m_active, animator, &SkinningGroupMember::indexInActive);
		}
	}

	void CSkinningGroup::memberChanged(CAnimator& animator)
	{
		activate(animator);
		animator._member.hasChanged = true;
		m_needsRules = true;
	}

	void CSkinningGroup::activateAll()
	{
		for (CAnimator* animator : m_members) activate(*animator);
	}

	SkinningKind* CSkinningGroup::getKind(const SkinningKind::Key& key, double length)
	{
		for (const std::unique_ptr<SkinningKind>& kind : m_kinds)
		{
			if (kind->key == key) return kind.get();
		}
		const double bucketCount = glm::ceil(length / glm::abs(key.speed) * MAX_BUCKETS_PER_SECOND);
		m_kinds.push_back(std::make_unique<SkinningKind>());
		SkinningKind& kind = *m_kinds.back();
		kind.id = m_system->createKindId();
		kind.key = key;
		kind.length = length;
		kind.bucketCount = uint32_t(glm::clamp(bucketCount, 1.0, double(m_settings.maxUniquePoses)));
		kind.isSharing = false;
		kind.countedMembers = 0;
		return &kind;
	}

	void CSkinningGroup::updateKind(CAnimator& animator, double clock)
	{
		SkinningKind* kind = nullptr;
		SkinningKind::Key key;
		if (m_settings.maxUniquePoses > 0 && animator.getKindKey(key))
		{
			key.speed = getCommonSpeed(key.speed, m_settings.speedTolerance);
			kind = getKind(key, animator.getBaseLayer().getMotion().getLength());
		}
		if (kind != animator._member.kind)
		{
			leaveKind(animator);
			animator._member.kind = kind;
			if (kind != nullptr) addToList(kind->members, animator, &SkinningGroupMember::indexInKind);
		}
		updateCount(animator, clock);
	}

	void CSkinningGroup::leaveKind(CAnimator& animator)
	{
		SkinningGroupMember& member = animator._member;
		if (member.kind == nullptr) return;

		if (member.isCounted) --member.kind->countedMembers;
		member.isCounted = false;
		removeFromList(member.kind->members, animator, &SkinningGroupMember::indexInKind);
		member.kind = nullptr;
		m_needsRules = true;
	}

	void CSkinningGroup::updateCount(CAnimator& animator, double clock)
	{
		SkinningGroupMember& member = animator._member;
		const bool isCounted = member.kind != nullptr && !animator.hasVisibleLayers(clock);
		if (isCounted == member.isCounted) return;

		member.isCounted = isCounted;
		member.kind->countedMembers += isCounted ? 1 : size_t(-1);
		m_needsRules = true;
	}

	void CSkinningGroup::applyRules(double clock)
	{
		if (!m_needsRules) return;

		for (CAnimator* animator : m_active)
		{
			if (animator->_member.hasChanged) updateKind(*animator, clock);
		}

		const size_t limit = m_settings.maxUniquePoses;
		for (size_t i = 0; i < m_kinds.size();)
		{
			SkinningKind& kind = *m_kinds[i];
			if (kind.members.empty())
			{
				std::swap(m_kinds[i], m_kinds.back());
				m_kinds.pop_back();
				continue;
			}
			const bool isSharing = kind.isSharing ? kind.countedMembers * 4 >= limit * 3 : kind.countedMembers > limit;
			if (isSharing != kind.isSharing)
			{
				kind.isSharing = isSharing;
				for (CAnimator* animator : kind.members) memberChanged(*animator);
			}
			++i;
		}

		countExtraPoses();
		for (CAnimator* animator : m_active)
		{
			if (!animator->_member.hasChanged) continue;
			animator->_member.hasChanged = false;
			followBucket(*animator, clock);
		}
		m_needsRules = false;
	}

	void CSkinningGroup::countExtraPoses()
	{
		m_extraPoseCount = 0;
		m_fades.clear();
		for (const CAnimator* animator : m_active)
		{
			const SkinningGroupMember& member = animator->_member;
			if (!member.needsExtraPose || member.hasChanged) continue;
			if (!member.key.isFade() || m_fades.insert(member.key).second) ++m_extraPoseCount;
		}
	}

	void CSkinningGroup::followBucket(CAnimator& animator, double clock)
	{
		const SkinningKind* kind = animator._member.kind;
		AnimationLayer& layer = animator.getBaseLayer();
		Motion& motion = layer.getMotion();
		animator.settleRootMotion();
		motion.stopFollowing(clock);
		if (kind == nullptr || !kind->isSharing) return;

		const bool isStart = animator._baseChange == CAnimator::BaseChange::STARTS;
		const BucketTime time = getNearestBucket(*kind, motion.getPosition(clock), clock, isStart);
		if (isStart && !motion.isLooping() && time.startClock > clock) layer.delayFade(time.startClock);

		const double offset = glm::abs(motion.getBucketOffset(time, clock));
		const bool jumps = offset < SAME_TIME || animator._baseChange >= CAnimator::BaseChange::JUMPS;
		motion.follow(time, clock, jumps ? 0.0 : offset / (CATCH_UP_SPEED * glm::abs(time.speed)));

		const Fade& fade = layer.getFade();
		if ((jumps && clock >= fade.getEnd()) || animator.hasVisibleLayers(clock)) return;
		//halfway, so that a fade is recognized before it begins. Without a duration it only waits, and shows what was there before
		PoseKey key;
		const bool hasKey = layer.getPoseKey(fade.duration > 0.0 ? fade.start + 0.5 * fade.duration : clock, key);
		if (hasKey && !key.isFade()) return;
		if (hasKey && m_fades.count(key) > 0) return;
		if (m_extraPoseCount < m_settings.maxUniquePoses)
		{
			++m_extraPoseCount;
			if (hasKey) m_fades.insert(key);
			return;
		}
		if (clock < fade.getEnd()) layer.skipFade(clock);
		motion.follow(time, clock, 0.0);
	}

	void CSkinningGroup::assignPoses(double clock)
	{
		for (size_t i = 0; i < m_active.size();)
		{
			CAnimator& animator = *m_active[i];
			SkinningGroupMember& member = animator._member;
			updateCount(animator, clock);

			PoseKey key;
			const bool canShare = member.kind != nullptr && member.kind->isSharing && member.isCounted;
			const bool hasKey = canShare && animator.getBaseLayer().getPoseKey(clock, key);
			member.needsExtraPose = canShare && (!hasKey || key.isFade());
			if (!hasKey || !m_system->isSharingEnabled())
			{
				stopSharing(animator);
				member.key = hasKey ? key : PoseKey();
			}
			else if (!member.isSharing || !(member.key == key))
			{
				setSharedPose(animator, key);
			}

			if (animator.hasSettled(clock))
			{
				removeFromList(m_active, animator, &SkinningGroupMember::indexInActive);
			}
			else
			{
				++i;
			}
		}
	}

	void CSkinningGroup::setSharedPose(CAnimator& animator, const PoseKey& key)
	{
		stopSharing(animator);
		auto [shared, isNew] = m_sharedPoses.try_emplace(key, animator._pose);
		if (!isNew)
		{
			m_system->showPose(animator, shared->second);
		}
		else if (animator._pose == CAnimationSystem::INVALID_POSE)
		{
			shared->second = m_system->createPose();
			m_system->showPose(animator, shared->second);
		}
		animator._member.isSharing = true;
		animator._member.key = key;
	}

	//it keeps the pose if nobody else shows it
	void CSkinningGroup::stopSharing(CAnimator& animator)
	{
		if (!animator._member.isSharing) return;
		animator._member.isSharing = false;
		if (m_system->getAnimatorCount(animator._pose) == 1)
		{
			m_sharedPoses.erase(animator._member.key);
		}
		else
		{
			m_system->leavePose(animator);
		}
	}
}
