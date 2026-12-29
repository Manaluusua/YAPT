#include <Animation/AnimationLayer.h>
#include <Animation/BoundClip.h>
#include <utility>

namespace YAPT
{
	AnimationLayer::AnimationLayer(size_t boneCount, LayerMode mode, CBoneMask* mask, float weight)
		:m_boneCount(boneCount),
		m_mode(mode),
		m_mask(mask),
		m_fadesFromSnapshot(false)
	{
		setWeight(weight, 0.0, 0.0);
	}

	bool AnimationLayer::isFading(double clock) const
	{
		const float weight = m_fade.getValue(clock);
		return weight > 0.f && weight < 1.f;
	}

	void AnimationLayer::play(Motion&& motion, double fadeDuration, double clock, const RootMotionSource* rootMotion)
	{
		const float weight = m_fade.getValue(clock);
		if (weight == 1.f || (weight > 0.f && fadeDuration == 0.0))
		{
			m_previousMotion = std::move(m_motion);
			m_fadesFromSnapshot = false;
		}
		else if (weight > 0.f)
		{
			takeSnapshot(clock, rootMotion);
		}
		//otherwise nothing of the current motion was visible yet, and what fades out goes on
		m_motion = std::move(motion);
		m_fade = { fadeDuration > 0.0 ? 0.f : 1.f, 1.f, clock, fadeDuration };
	}

	void AnimationLayer::delayFade(double start)
	{
		m_fade.from = 0.f;
		m_fade.start = start;
	}

	void AnimationLayer::skipFade(double clock)
	{
		m_fade.start = glm::min(m_fade.start, clock);
		m_fade.duration = 0.0;
	}

	bool AnimationLayer::isVisible(double clock) const
	{
		if (m_weight.getValue(clock) == 0.f) return false;
		auto isMotionVisible = [&](const Motion& motion) { return !motion.getClips().empty() && motion.getEndWeight(clock) > 0.f; };
		const float weight = m_fade.getValue(clock);
		return (weight < 1.f && (m_fadesFromSnapshot || isMotionVisible(m_previousMotion))) || (weight > 0.f && isMotionVisible(m_motion));
	}

	bool AnimationLayer::hasSettled(double clock) const
	{
		return clock >= m_weight.getEnd() && clock >= m_fade.getEnd() && m_motion.isEndWeightSettled(clock) && m_motion.hasSettled(clock);
	}

	bool AnimationLayer::getPoseKey(double clock, PoseKey& key) const
	{
		key = PoseKey();
		const float weight = m_fade.getValue(clock);
		if (weight == 1.f) return m_motion.getBucket(clock, key.to);
		if (m_fadesFromSnapshot) return false;
		if (weight == 0.f) return m_previousMotion.getBucket(clock, key.to);
		key.fadeStart = m_fade.start;
		key.fadeDuration = m_fade.duration;
		return m_previousMotion.getBucket(clock, key.from) && m_motion.getBucket(clock, key.to);
	}

	void AnimationLayer::setWeight(float weight, double fadeDuration, double clock)
	{
		weight = glm::clamp(weight, 0.f, 1.f);
		m_weight = { fadeDuration > 0.0 ? m_weight.getValue(clock) : weight, weight, clock, fadeDuration };
	}

	void AnimationLayer::takeSnapshot(double clock, const RootMotionSource* rootMotion)
	{
		GroundMotion velocity;
		if (rootMotion != nullptr)
		{
			constexpr double INTERVAL = 1.0 / 60.0;
			velocity = calculateMovement(*rootMotion, clock - 0.5 * INTERVAL, clock + 0.5 * INTERVAL);
			velocity.x /= INTERVAL;
			velocity.z /= INTERVAL;
			velocity.angle /= INTERVAL;
		}
		m_snapshotVelocity = velocity;

		if (!m_fadesFromSnapshot)
		{
			m_snapshotRecipe.clear();
			m_snapshotClips.clear();
		}
		//the last snapshot is one of the sources. When it wasn't calculated yet, that is still a step before this one
		m_snapshot.resize(m_boneCount);
		appendStep(m_snapshotRecipe, clock, rootMotion, 1.f, m_snapshot.data());
		for (const Motion* motion : { &m_previousMotion, &m_motion })
		{
			for (const MotionClip& clip : motion->getClips()) m_snapshotClips.push_back(clip.samples);
		}
		m_previousMotion = Motion();
		m_fadesFromSnapshot = true;
	}

	void AnimationLayer::takeSnapshotRecipe(PoseRecipe& recipe, Vector<RCObjectPtr<BoundClip>>& clips)
	{
		recipe.append(m_snapshotRecipe);
		for (const RCObjectPtr<BoundClip>& clip : m_snapshotClips) clips.push_back(clip);
		m_snapshotRecipe.clear();
		m_snapshotClips.clear();
	}

	void AnimationLayer::appendTo(PoseRecipe& recipe, double clock, const RootMotionSource* rootMotion) const
	{
		appendStep(recipe, clock, rootMotion, m_weight.getValue(clock), nullptr);
	}

	void AnimationLayer::appendStep(PoseRecipe& recipe, double clock, const RootMotionSource* rootMotion, float weight, LayerBone* snapshot) const
	{
		const size_t firstSource = recipe.sources.size();
		const float fade = m_fade.getValue(clock);
		if (m_fadesFromSnapshot && weight * (1.f - fade) > 0.f)
		{
			recipe.sources.push_back({ nullptr, m_snapshot.data(), nullptr, false, 0.0, weight * (1.f - fade) });
		}
		appendSources(recipe, m_previousMotion, clock, rootMotion, weight * (1.f - fade));
		appendSources(recipe, m_motion, clock, rootMotion, weight * fade);

		const size_t sourceCount = recipe.sources.size() - firstSource;
		if (sourceCount > 0 || snapshot != nullptr)
		{
			recipe.steps.push_back({ sourceCount, m_mode, m_mask.get(), snapshot });
		}
	}

	void AnimationLayer::appendSources(PoseRecipe& recipe, const Motion& motion, double clock, const RootMotionSource* rootMotion, float weight)
	{
		weight *= motion.getEndWeight(clock);
		for (const MotionClip& clip : motion.getClips())
		{
			PoseSource source;
			source.clip = clip.samples.get();
			source.snapshot = nullptr;
			source.rootMotion = nullptr;
			source.withTurning = false;
			source.time = motion.getClipTime(clip, clock);
			source.weight = weight * motion.getWeight(clip, clock);
			if (source.weight == 0.f) continue;

			if (rootMotion != nullptr)
			{
				source.rootMotion = clip.samples->getRootMotionTrack(*rootMotion->skeleton, rootMotion->bone);
				source.withTurning = rootMotion->withTurning;
			}
			recipe.sources.push_back(source);
		}
	}

	GroundMotion AnimationLayer::calculateMovement(const RootMotionSource& source, double from, double to) const
	{
		GroundMotion movement;
		for (double time = from; time < to;)
		{
			if (m_fade.from == 1.f || time >= m_fade.getEnd())
			{
				return movement * m_motion.calculateMovement(source, time, to);
			}

			const double end = glm::min(m_fade.getStepEnd(time), to);
			GroundMotion previous;
			if (m_fadesFromSnapshot)
			{
				previous.x = m_snapshotVelocity.x * (end - time);
				previous.z = m_snapshotVelocity.z * (end - time);
				previous.angle = m_snapshotVelocity.angle * (end - time);
			}
			else
			{
				previous = m_previousMotion.calculateMovement(source, time, end);
			}
			movement = movement * mix(previous, m_motion.calculateMovement(source, time, end), m_fade.getValue(0.5 * (time + end)));
			time = end;
		}
		return movement;
	}
}
