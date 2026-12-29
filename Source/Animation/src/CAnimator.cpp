#include <Animation/CAnimator.h>
#include <Animation/CAnimationSystem.h>
#include <Common/Logger.h>
#include <algorithm>
#include <assert.h>
#include <utility>

namespace YAPT
{
	namespace
	{
		//with a sum of 1, empty when all of them are 0
		Vector<float> normalizeWeights(Vector<float> weights)
		{
			float sum = 0.f;
			for (float& weight : weights)
			{
				weight = glm::max(weight, 0.f);
				sum += weight;
			}
			if (sum == 0.f) return {};
			for (float& weight : weights) weight /= sum;
			return weights;
		}
	}

	CAnimator::CAnimator(CAnimationSystem* system, CSkeleton* skeleton, Skin* const* skins, size_t skinCount, const void* shareKey)
		:_index(0),
		_pose(CAnimationSystem::INVALID_POSE),
		_needsEvaluation(true),
		_baseChange(BaseChange::JUMPS),
		m_system(system),
		m_skeleton(skeleton),
		m_vertexCount(0),
		m_shareKey(shareKey),
		m_screenSize(1.f),
		m_hasPlayed(false),
		m_rootMotionMode(RootMotionMode::KEEP),
		m_rootMotionSource({ skeleton, INVALID_BONE, false }),
		m_rootMotionClock(system->getTime())
	{
		m_skins.reserve(skinCount);
		for (size_t i = 0; i < skinCount; ++i)
		{
			m_skins.push_back(static_cast<CSkin*>(skins[i]));
			m_skins.back()->setUsedByAnimator();
			m_vertexCount += m_skins.back()->getVertexCount();
		}
		m_layers.emplace_back(skeleton->getBoneCount(), LayerMode::OVERRIDE, nullptr, 1.f);
	}

	Skin* CAnimator::getSkin(size_t index) const
	{
		assert(index < m_skins.size());
		return m_skins[index].get();
	}

	bool CAnimator::play(AnimationClip* clip, const PlaySettings& settings, uint32_t layer)
	{
		const MixEntry entry = { clip, 1.f, 0.f };
		return playMix(&entry, clip != nullptr ? 1 : 0, settings, layer);
	}

	bool CAnimator::playMix(const MixEntry* entries, size_t entryCount, const PlaySettings& settings, uint32_t layerIndex)
	{
		assert(!m_system->isUpdating() && layerIndex < m_layers.size());

		AnimationLayer& layer = m_layers[layerIndex];
		const bool isAdditive = layer.getMode() == LayerMode::ADDITIVE;
		if (isAdditive && settings.referenceClip != nullptr && !isPlayable(settings.referenceClip)) return false;
		Vector<float> weights;
		for (size_t i = 0; i < entryCount; ++i)
		{
			if (!isPlayable(entries[i].clip)) return false;
			weights.push_back(entries[i].weight);
		}
		weights = normalizeWeights(std::move(weights));
		if (weights.size() != entryCount)
		{
			YAPT_LOG_ERROR("All clips of a mix have a weight of 0");
			return false;
		}

		const double clock = m_system->getTime();
		const RootMotionSource* rootMotion = getRootMotionSource(layerIndex);
		if (layerIndex == BASE_LAYER)
		{
			settleRootMotion();
		}
		if (rootMotion != nullptr && layer.isFading(clock))
		{
			m_system->convertRequestedClips(nullptr);
		}

		Vector<MotionClip> clips;
		for (size_t i = 0; i < entryCount; ++i)
		{
			CAnimationClip* clip = static_cast<CAnimationClip*>(entries[i].clip);
			CAnimationClip* reference = settings.referenceClip != nullptr ? static_cast<CAnimationClip*>(settings.referenceClip) : clip;
			clips.push_back({ clip, isAdditive ? reference : nullptr, settings.referenceTime, nullptr, entries[i].phaseOffset, weights[i], weights[i] });
			clips.back().samples = requestSamples(clips.back());
		}

		double fadeDuration = glm::max(settings.fadeDuration, 0.f);
		Motion motion(std::move(clips), settings, clock);
		BaseChange change = BaseChange::STARTS;
		if (layerIndex == BASE_LAYER)
		{
			//there is nothing to fade from yet
			if (!m_hasPlayed)
			{
				fadeDuration = 0.0;
				change = BaseChange::JUMPS;
			}
			m_hasPlayed = true;
		}
		else if (!settings.loop && !settings.holdAtEnd)
		{
			motion.setFadeOut(fadeDuration);
		}

		layer.play(std::move(motion), fadeDuration, clock, rootMotion);
		setChanged(layerIndex, change);
		_needsEvaluation = true;
		return true;
	}

	bool CAnimator::isPlayable(const AnimationClip* clip) const
	{
		CSkeleton* skeleton = static_cast<CSkeleton*>(clip->getSkeleton());
		const Retargeter* retargeter = m_system->getRetargeter(skeleton, m_skeleton.get());
		if (retargeter == nullptr || retargeter->getReport().matchCount > 0) return true;

		YAPT_LOG_ERROR("Animation clip %s is made for skeleton %s, which has no bones in common with %s", clip->getName(), skeleton->getName(), m_skeleton->getName());
		return false;
	}

	BoundClip* CAnimator::requestSamples(const MotionClip& clip)
	{
		return clip.reference.get() != nullptr ? m_system->requestDifference(clip.clip.get(), clip.reference.get(), clip.referenceTime, m_skeleton.get()) :
			m_system->requestClip(clip.clip.get(), m_skeleton.get());
	}

	void CAnimator::requestClips()
	{
		for (AnimationLayer& layer : m_layers)
		{
			for (Motion* motion : { &layer.getPreviousMotion(), &layer.getMotion() })
			{
				for (MotionClip& clip : motion->getClips())
				{
					BoundClip* samples = requestSamples(clip);
					_needsEvaluation = _needsEvaluation || samples != clip.samples.get();
					clip.samples = samples;
				}
			}
		}
		setChanged(BASE_LAYER, BaseChange::GOES_ON);
	}

	void CAnimator::setMixWeights(const float* weights, size_t weightCount, float fadeDuration, uint32_t layer)
	{
		assert(weightCount == getClipCount(layer));
		Vector<float> normalized;
		normalized.assign(weights, weights + weightCount);
		normalized = normalizeWeights(std::move(normalized));
		if (!normalized.empty())
		{
			getMotionForChange(layer, BaseChange::GOES_ON).setWeights(normalized, glm::max(fadeDuration, 0.f), m_system->getTime());
		}
	}

	AnimationClip* CAnimator::getClip(size_t index, uint32_t layer) const
	{
		const Vector<MotionClip>& clips = getMotion(layer).getClips();
		return index < clips.size() ? clips[index].clip.get() : nullptr;
	}

	void CAnimator::setTime(float seconds, uint32_t layer)
	{
		getMotionForChange(layer, BaseChange::JUMPS).setTime(seconds, m_system->getTime());
	}

	float CAnimator::getTime(uint32_t layer) const
	{
		return float(getMotion(layer).getTime(m_system->getTime()));
	}

	void CAnimator::setSpeed(float speed, uint32_t layer)
	{
		getMotionForChange(layer, BaseChange::GOES_ON).setSpeed(speed, m_system->getTime());
	}

	uint32_t CAnimator::addLayer(LayerMode mode, BoneMask* maskInterface, float weight)
	{
		assert(!m_system->isUpdating());

		CBoneMask* mask = static_cast<CBoneMask*>(maskInterface);
		if (mask != nullptr && !mask->getSkeletonInternal().isEqual(*m_skeleton))
		{
			YAPT_LOG_ERROR("A bone mask is made for skeleton %s and can't be used for %s", mask->getSkeleton()->getName(), m_skeleton->getName());
			return INVALID_LAYER;
		}
		m_layers.emplace_back(m_skeleton->getBoneCount(), mode, mask, weight);
		return uint32_t(m_layers.size() - 1);
	}

	void CAnimator::setLayerWeight(uint32_t layer, float weight, float fadeDuration)
	{
		assert(!m_system->isUpdating() && layer != BASE_LAYER && layer < m_layers.size());
		m_layers[layer].setWeight(weight, glm::max(fadeDuration, 0.f), m_system->getTime());
		setChanged(layer, BaseChange::NONE);
	}

	void CAnimator::stopLayer(uint32_t layer, float fadeDuration)
	{
		PlaySettings settings;
		settings.fadeDuration = fadeDuration;
		play(nullptr, settings, layer);
	}

	const Motion& CAnimator::getMotion(uint32_t layer) const
	{
		assert(layer < m_layers.size());
		return m_layers[layer].getMotion();
	}

	Motion& CAnimator::getMotionForChange(uint32_t layer, BaseChange change)
	{
		assert(!m_system->isUpdating() && layer < m_layers.size());
		if (layer == BASE_LAYER)
		{
			settleRootMotion();
		}
		setChanged(layer, change);
		return m_layers[layer].getMotion();
	}

	void CAnimator::setChanged(uint32_t layer, BaseChange change)
	{
		if (layer == BASE_LAYER)
		{
			_baseChange = std::max(_baseChange, change);
		}
		if (m_group.get() == nullptr) return;

		if (layer == BASE_LAYER)
		{
			m_group->memberChanged(*this);
		}
		else
		{
			m_group->activate(*this);
		}
	}

	void CAnimator::setSkinningGroup(SkinningGroup* groupInterface)
	{
		assert(!m_system->isUpdating());
		CSkinningGroup* group = static_cast<CSkinningGroup*>(groupInterface);
		assert(group == nullptr || group->getSystem() == m_system.get());
		if (group == m_group.get()) return;

		if (m_group.get() != nullptr)
		{
			settleRootMotion();
			getBaseLayer().getMotion().stopFollowing(m_system->getTime());
			m_group->removeMember(*this);
		}
		m_group = group;
		if (group != nullptr)
		{
			group->addMember(*this);
		}
	}

	void CAnimator::setScreenSize(float size)
	{
		assert(!m_system->isUpdating() && size >= 0.f);
		m_screenSize = size;
	}

	bool CAnimator::getKindKey(SkinningKind::Key& key) const
	{
		const Motion& motion = getMotion(BASE_LAYER);
		if (m_shareKey == nullptr || motion.getClips().size() != 1 || motion.getSpeed() == 0.0) return false;

		const RootMotionSource* rootMotion = getRootMotionSource(BASE_LAYER);
		key.shareKey = m_shareKey;
		key.clip = motion.getClips()[0].samples.get();
		key.loop = motion.isLooping();
		key.speed = motion.getSpeed();
		key.rootMotionMode = m_rootMotionMode;
		key.withTurning = rootMotion != nullptr && rootMotion->withTurning;
		key.rootMotionBone = rootMotion != nullptr ? rootMotion->bone : INVALID_BONE;
		return true;
	}

	bool CAnimator::hasVisibleLayers(double clock) const
	{
		for (size_t i = BASE_LAYER + 1; i < m_layers.size(); ++i)
		{
			if (m_layers[i].isVisible(clock)) return true;
		}
		return false;
	}

	bool CAnimator::hasSettled(double clock) const
	{
		for (const AnimationLayer& layer : m_layers)
		{
			if (!layer.hasSettled(clock)) return false;
		}
		return true;
	}

	void CAnimator::appendTo(PoseRecipe& recipe) const
	{
		for (uint32_t i = 0; i < m_layers.size(); ++i)
		{
			m_layers[i].appendTo(recipe, m_system->getTime(), getRootMotionSource(i));
		}
	}

	void CAnimator::takeSnapshotRecipe(PoseRecipe& recipe, Vector<RCObjectPtr<BoundClip>>& clips)
	{
		for (AnimationLayer& layer : m_layers)
		{
			layer.takeSnapshotRecipe(recipe, clips);
		}
	}

	bool CAnimator::setRootMotion(const RootMotionSettings& settings)
	{
		assert(!m_system->isUpdating());

		const uint32_t bone = settings.boneName != nullptr ? m_skeleton->findBone(settings.boneName) : INVALID_BONE;
		if (settings.boneName != nullptr && bone == INVALID_BONE)
		{
			YAPT_LOG_ERROR("Skeleton %s has no bone %s for root motion", m_skeleton->getName(), settings.boneName);
			return false;
		}

		settleRootMotion();
		m_rootMotionMode = settings.mode;
		m_rootMotionSource.bone = bone;
		m_rootMotionSource.withTurning = settings.withTurning;
		m_layers[BASE_LAYER].stopSnapshot();
		setChanged(BASE_LAYER, BaseChange::GOES_ON);
		_needsEvaluation = true;
		return true;
	}

	const RootMotionSource* CAnimator::getRootMotionSource(uint32_t layer) const
	{
		return layer == BASE_LAYER && m_rootMotionMode != RootMotionMode::KEEP ? &m_rootMotionSource : nullptr;
	}

	void CAnimator::settleRootMotion()
	{
		const double clock = m_system->getTime();
		if (m_rootMotionMode == RootMotionMode::EXTRACT && clock != m_rootMotionClock)
		{
			m_system->convertRequestedClips(nullptr);
			const AnimationLayer& layer = m_layers[BASE_LAYER];
			//going back has to undo exactly what going forward did
			const GroundMotion movement = clock > m_rootMotionClock ? layer.calculateMovement(m_rootMotionSource, m_rootMotionClock, clock) :
				invert(layer.calculateMovement(m_rootMotionSource, clock, m_rootMotionClock));
			m_rootMotion = m_rootMotion * movement;
		}
		m_rootMotionClock = clock;
	}

	GroundMotion CAnimator::takeRootMotion()
	{
		settleRootMotion();
		const GroundMotion motion = m_rootMotion;
		m_rootMotion = GroundMotion();
		return motion;
	}

	void CAnimator::allReferencesReleased()
	{
		if (m_group.get() != nullptr)
		{
			m_group->removeMember(*this);
		}
		m_system->animatorReleased(this);
		RCObject::allReferencesReleased();
	}
}
