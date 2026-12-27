#include <Animation/BoundClip.h>
#include <Animation/CAnimationClip.h>
#include <Animation/CSkeleton.h>
#include <Animation/PoseEvaluation.h>
#include <Common/Atomic.h>
#include <Common/Profiler.h>
#include <assert.h>

namespace YAPT
{
	namespace
	{
		//in seconds. Without it, rounding would let some keys act one sample late
		constexpr float KEY_TIME_TOLERANCE = 1e-5f;

		//compared with the bone that a clip moves the most. Many files have keys for bones that don't move
		constexpr float MIN_ROOT_MOVEMENT = 0.01f;

		Atomic<uint64_t> s_nextId;

		vec3p readValue(const float* values, size_t index, vec3p*)
		{
			return vec3p(values[index * 3], values[index * 3 + 1], values[index * 3 + 2]);
		}

		quatp readValue(const float* values, size_t index, quatp*)
		{
			return quatp(values[index * 4 + 3], values[index * 4], values[index * 4 + 1], values[index * 4 + 2]);
		}

		vec3p interpolateLinear(const vec3p& a, const vec3p& b, float t) { return glm::mix(a, b, t); }
		quatp interpolateLinear(const quatp& a, const quatp& b, float t) { return glm::slerp(glm::normalize(a), glm::normalize(b), t); }

		vec3p finishSample(const vec3p& value, const vec3p*) { return value; }
		//previous: the sample before, nullptr for the first one
		quatp finishSample(const quatp& value, const quatp* previous)
		{
			quatp rotation = glm::normalize(value);
			return previous != nullptr && glm::dot(rotation, *previous) < 0.f ? -rotation : rotation;
		}

		//key: the last one at or before the previous time, which was not later
		template<typename T>
		T evaluateChannel(const AnimationChannelDefinition& channel, float time, size_t& key)
		{
			while (key + 1 < channel.keyCount && channel.times[key + 1] <= time + KEY_TIME_TOLERANCE) ++key;

			bool isSpline = channel.interpolation == ChannelInterpolation::CUBIC_SPLINE;
			auto getValue = [&](size_t index) { return readValue(channel.values, isSpline ? index * 3 + 1 : index, (T*)nullptr); };

			if (key + 1 == channel.keyCount || time <= channel.times[key] || channel.interpolation == ChannelInterpolation::STEP)
			{
				return getValue(key);
			}

			float interval = channel.times[key + 1] - channel.times[key];
			float t = (time - channel.times[key]) / interval;
			if (!isSpline)
			{
				return interpolateLinear(getValue(key), getValue(key + 1), t);
			}

			T outTangent = readValue(channel.values, key * 3 + 2, (T*)nullptr);
			T inTangent = readValue(channel.values, (key + 1) * 3, (T*)nullptr);
			float t2 = t * t;
			float t3 = t2 * t;
			return getValue(key) * (2.f * t3 - 3.f * t2 + 1.f) + outTangent * ((t3 - 2.f * t2 + t) * interval) +
				getValue(key + 1) * (3.f * t2 - 2.f * t3) + inTangent * ((t3 - t2) * interval);
		}

		float getSampleTime(float duration, size_t sample, size_t sampleCount)
		{
			return sample + 1 == sampleCount ? duration : float(double(duration) * double(sample) / double(sampleCount - 1));
		}

		template<typename T>
		void convertChannel(const AnimationChannelDefinition& channel, float duration, size_t sampleCount, size_t trackCount, T* samples)
		{
			size_t key = 0;
			for (size_t i = 0; i < sampleCount; ++i)
			{
				T* sample = samples + i * trackCount;
				*sample = finishSample(evaluateChannel<T>(channel, getSampleTime(duration, i, sampleCount), key), i > 0 ? sample - trackCount : nullptr);
			}
		}
	}

	BoundClip::BoundClip()
		:m_id(s_nextId.fetchAdd(1)),
		m_sampleCount(0),
		m_samplesPerSecond(0.0),
		m_isMovingBoneKnown(false),
		m_movingBone(INVALID_BONE)
	{
	}

	void BoundClip::setLength(double duration)
	{
		//the tolerance keeps rounded durations from getting an interval more
		size_t intervals = duration > 0.0 ? glm::max(size_t(glm::ceil(duration * SAMPLES_PER_SECOND - 1e-3)), size_t(1)) : 0;
		m_sampleCount = intervals + 1;
		m_samplesPerSecond = duration > 0.0 ? double(intervals) / duration : 0.0;
	}

	void BoundClip::reserveSamples()
	{
		m_rotations.samples.resize(m_rotations.bones.size() * m_sampleCount);
		m_translations.samples.resize(m_translations.bones.size() * m_sampleCount);
		m_scales.samples.resize(m_scales.bones.size() * m_sampleCount);
	}

	void BoundClip::reserve(const CAnimationClip& clip)
	{
		setLength(clip.getDuration());
		for (size_t i = 0; i < clip.getChannelCount(); ++i)
		{
			const AnimationChannelDefinition& channel = clip.getChannel(i);
			Vector<uint32_t>& bones = channel.path == ChannelPath::ROTATION ? m_rotations.bones :
				channel.path == ChannelPath::TRANSLATION ? m_translations.bones : m_scales.bones;
			bones.push_back(channel.bone);
		}
		reserveSamples();
	}

	void BoundClip::convert(const CAnimationClip& clip)
	{
		YAPT_PROFILE_SCOPE("Convert clip");

		quatp* rotations = m_rotations.samples.data();
		vec3p* translations = m_translations.samples.data();
		vec3p* scales = m_scales.samples.data();
		for (size_t i = 0; i < clip.getChannelCount(); ++i)
		{
			const AnimationChannelDefinition& channel = clip.getChannel(i);
			switch (channel.path)
			{
			case ChannelPath::ROTATION:
				convertChannel(channel, clip.getDuration(), m_sampleCount, m_rotations.bones.size(), rotations++);
				break;
			case ChannelPath::TRANSLATION:
				convertChannel(channel, clip.getDuration(), m_sampleCount, m_translations.bones.size(), translations++);
				break;
			case ChannelPath::SCALE:
				convertChannel(channel, clip.getDuration(), m_sampleCount, m_scales.bones.size(), scales++);
				break;
			}
		}
	}

	void BoundClip::reserveRetargeted(const CAnimationClip& clip, const Retargeter& retargeter)
	{
		setLength(clip.getDuration());
		retargeter.findAnimatedBones(clip, m_rotations.bones, m_translations.bones);
		reserveSamples();
	}

	void BoundClip::convertRetargeted(const CAnimationClip& clip, const Retargeter& retargeter, Retargeter::Scratch& scratch)
	{
		YAPT_PROFILE_SCOPE("Retarget clip");

		const size_t rotationCount = m_rotations.bones.size();
		for (size_t i = 0; i < m_sampleCount; ++i)
		{
			const float time = getSampleTime(clip.getDuration(), i, m_sampleCount);
			for (size_t k = 0; k < clip.getChannelCount(); ++k)
			{
				const AnimationChannelDefinition& channel = clip.getChannel(k);
				BoneTransform& transform = scratch.sourcePose[channel.bone];
				if (channel.path == ChannelPath::ROTATION)
				{
					transform.rotation = glm::normalize(evaluateChannel<quatp>(channel, time, scratch.channelKeys[k]));
				}
				else if (channel.path == ChannelPath::TRANSLATION)
				{
					transform.translation = evaluateChannel<vec3p>(channel, time, scratch.channelKeys[k]);
				}
			}

			quatp* rotations = m_rotations.samples.data() + i * rotationCount;
			retargeter.retarget(m_rotations.bones, m_translations.bones, scratch, rotations, m_translations.samples.data() + i * m_translations.bones.size());
			for (size_t k = 0; k < rotationCount; ++k)
			{
				rotations[k] = finishSample(rotations[k], i > 0 ? rotations + k - rotationCount : nullptr);
			}
		}
	}

	BoundClip* BoundClip::getDifference(const BoundClip& reference, float time)
	{
		RCObjectPtr<BoundClip>& difference = m_differences[{ reference.m_id, time }];
		if (difference.get() == nullptr)
		{
			difference = new BoundClip();
			difference->Release();
		}
		return difference.get();
	}

	void BoundClip::reserveDifference(const BoundClip& clip, const CSkeleton& skeleton)
	{
		m_sampleCount = clip.m_sampleCount;
		m_samplesPerSecond = clip.m_samplesPerSecond;
		const auto reserveTracks = [](auto& tracks, const auto& source)
		{
			tracks.bones = source.bones;
			tracks.samples.resize(source.samples.size());
		};
		reserveTracks(m_rotations, clip.m_rotations);
		reserveTracks(m_translations, clip.m_translations);
		reserveTracks(m_scales, clip.m_scales);
		m_referencePose.assign(skeleton.getRestPose(), skeleton.getRestPose() + skeleton.getBoneCount());
	}

	void BoundClip::convertDifference(const BoundClip& clip, const BoundClip& reference, double referenceTime)
	{
		YAPT_PROFILE_SCOPE("Convert additive clip");

		const double duration = reference.m_samplesPerSecond > 0.0 ? double(reference.m_sampleCount - 1) / reference.m_samplesPerSecond : 0.0;
		reference.sample(glm::clamp(referenceTime, 0.0, duration), m_referencePose.data());
		for (size_t i = 0; i < m_rotations.samples.size(); ++i)
		{
			const quatp& pose = m_referencePose[m_rotations.bones[i % m_rotations.bones.size()]].rotation;
			m_rotations.samples[i] = glm::normalize(glm::conjugate(pose) * clip.m_rotations.samples[i]);
		}
		for (size_t i = 0; i < m_translations.samples.size(); ++i)
		{
			m_translations.samples[i] = clip.m_translations.samples[i] - m_referencePose[m_translations.bones[i % m_translations.bones.size()]].translation;
		}
		for (size_t i = 0; i < m_scales.samples.size(); ++i)
		{
			m_scales.samples[i] = clip.m_scales.samples[i] - m_referencePose[m_scales.bones[i % m_scales.bones.size()]].scale;
		}
	}

	template<typename RotationFunction, typename TranslationFunction, typename ScaleFunction>
	void BoundClip::visitTransforms(double time, const RotationFunction& onRotation, const TranslationFunction& onTranslation, const ScaleFunction& onScale) const
	{
		assert(isReserved());

		size_t last = m_sampleCount - 1;
		double position = time * m_samplesPerSecond;
		size_t first = glm::min(size_t(position), last > 0 ? last - 1 : 0);
		size_t second = glm::min(first + 1, last);
		float t = glm::min(float(position - double(first)), 1.f);
		float s = 1.f - t;

		const quatp* rotations0 = m_rotations.samples.data() + first * m_rotations.bones.size();
		const quatp* rotations1 = m_rotations.samples.data() + second * m_rotations.bones.size();
		for (size_t i = 0; i < m_rotations.bones.size(); ++i)
		{
			onRotation(m_rotations.bones[i], glm::normalize(rotations0[i] * s + rotations1[i] * t));
		}

		const vec3p* translations0 = m_translations.samples.data() + first * m_translations.bones.size();
		const vec3p* translations1 = m_translations.samples.data() + second * m_translations.bones.size();
		for (size_t i = 0; i < m_translations.bones.size(); ++i)
		{
			onTranslation(m_translations.bones[i], translations0[i] * s + translations1[i] * t);
		}

		const vec3p* scales0 = m_scales.samples.data() + first * m_scales.bones.size();
		const vec3p* scales1 = m_scales.samples.data() + second * m_scales.bones.size();
		for (size_t i = 0; i < m_scales.bones.size(); ++i)
		{
			onScale(m_scales.bones[i], scales0[i] * s + scales1[i] * t);
		}
	}

	void BoundClip::sample(double time, BoneTransform* pose) const
	{
		visitTransforms(time,
			[pose](uint32_t bone, const quatp& rotation) { pose[bone].rotation = rotation; },
			[pose](uint32_t bone, const vec3p& translation) { pose[bone].translation = translation; },
			[pose](uint32_t bone, const vec3p& scale) { pose[bone].scale = scale; });
	}

	void BoundClip::addTo(LayerBone* bones, double time, float weight) const
	{
		visitTransforms(time,
			[=](uint32_t bone, const quatp& rotation) { bones[bone].addRotation(rotation, weight); },
			[=](uint32_t bone, const vec3p& translation) { bones[bone].addTranslation(translation, weight); },
			[=](uint32_t bone, const vec3p& scale) { bones[bone].addScale(scale, weight); });
	}

	const RootMotionTrack* BoundClip::getRootMotionTrack(const CSkeleton& skeleton, uint32_t bone)
	{
		assert(isReserved());

		if (bone == INVALID_BONE)
		{
			if (!m_isMovingBoneKnown)
			{
				m_movingBone = findMovingBone(skeleton);
				m_isMovingBoneKnown = true;
			}
			if (m_movingBone == INVALID_BONE) return nullptr;
			bone = m_movingBone;
		}

		auto track = m_rootMotionTracks.find(bone);
		if (track == m_rootMotionTracks.end())
		{
			track = m_rootMotionTracks.emplace(bone, RootMotionTrack(*this, skeleton, bone)).first;
		}
		return &track->second;
	}

	uint32_t BoundClip::findMovingBone(const CSkeleton& skeleton) const
	{
		struct Candidate
		{
			uint32_t bone;
			size_t depth;
			float movement; //in model space
		};
		Vector<Candidate> candidates;
		float largestMovement = 0.f;
		const size_t trackCount = m_translations.bones.size();
		for (size_t i = 0; i < trackCount; ++i)
		{
			vec3p low = m_translations.samples[i];
			vec3p high = low;
			for (size_t k = i; k < m_translations.samples.size(); k += trackCount)
			{
				low = glm::min(low, m_translations.samples[k]);
				high = glm::max(high, m_translations.samples[k]);
			}

			Candidate candidate = { m_translations.bones[i], 0, glm::length(high - low) };
			for (uint32_t parent = skeleton.getParents()[candidate.bone]; parent != INVALID_BONE; parent = skeleton.getParents()[parent])
			{
				const vec3p scale = glm::abs(skeleton.getRestPose()[parent].scale);
				candidate.movement *= glm::max(glm::max(scale.x, scale.y), scale.z);
				++candidate.depth;
			}
			largestMovement = glm::max(largestMovement, candidate.movement);
			candidates.push_back(candidate);
		}

		const Candidate* best = nullptr;
		for (const Candidate& candidate : candidates)
		{
			if (candidate.movement == 0.f || candidate.movement < largestMovement * MIN_ROOT_MOVEMENT) continue;
			if (best == nullptr || candidate.depth < best->depth || (candidate.depth == best->depth && candidate.bone < best->bone))
			{
				best = &candidate;
			}
		}
		return best != nullptr ? best->bone : INVALID_BONE;
	}
}
