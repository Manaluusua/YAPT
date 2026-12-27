#include <Animation/CAnimationClip.h>
#include <Common/Logger.h>
#include <string.h>

namespace YAPT
{
	namespace
	{
		size_t getFloatsPerKey(const AnimationChannelDefinition& channel)
		{
			size_t components = channel.path == ChannelPath::ROTATION ? 4 : 3;
			return channel.interpolation == ChannelInterpolation::CUBIC_SPLINE ? components * 3 : components;
		}

		bool areTimesAscending(const AnimationChannelDefinition& channel)
		{
			for (size_t i = 1; i < channel.keyCount; ++i)
			{
				if (!(channel.times[i] >= channel.times[i - 1])) return false;
			}
			return true;
		}
	}

	AnimationClip* createAnimationClip(const char* name, Skeleton* sourceSkeleton, const AnimationChannelDefinition* channels, size_t channelCount, float durationInSeconds)
	{
		if (!(durationInSeconds >= 0.f))
		{
			YAPT_LOG_ERROR("Animation clip %s has a negative duration", name);
			return nullptr;
		}
		for (size_t i = 0; i < channelCount; ++i)
		{
			if (channels[i].bone >= sourceSkeleton->getBoneCount() || channels[i].keyCount == 0 || !areTimesAscending(channels[i]))
			{
				YAPT_LOG_ERROR("Channel %zu of animation clip %s has no bone, no keys or times that are not ascending", i, name);
				return nullptr;
			}
		}
		return new CAnimationClip(name, static_cast<CSkeleton*>(sourceSkeleton), channels, channelCount, durationInSeconds);
	}

	CAnimationClip::CAnimationClip(const char* name, CSkeleton* skeleton, const AnimationChannelDefinition* channels, size_t channelCount, float duration)
		:m_name(name),
		m_skeleton(skeleton),
		m_duration(duration)
	{
		m_channels.assign(channels, channels + channelCount);
		size_t floatCount = 0;
		for (const AnimationChannelDefinition& channel : m_channels)
		{
			floatCount += channel.keyCount * (1 + getFloatsPerKey(channel));
		}
		m_data.resize(floatCount);

		float* data = m_data.data();
		for (AnimationChannelDefinition& channel : m_channels)
		{
			size_t valueCount = channel.keyCount * getFloatsPerKey(channel);
			memcpy(data, channel.times, channel.keyCount * sizeof(float));
			channel.times = data;
			data += channel.keyCount;
			memcpy(data, channel.values, valueCount * sizeof(float));
			channel.values = data;
			data += valueCount;
		}
	}

	BoundClip* CAnimationClip::getBoundClip(const Retargeter* retargeter)
	{
		Binding& binding = m_boundClips[retargeter != nullptr ? retargeter->getId() : 0];
		const uint64_t version = retargeter != nullptr ? retargeter->getVersion() : 0;
		if (binding.samples.get() == nullptr || binding.version != version)
		{
			binding.version = version;
			binding.samples = new BoundClip();
			binding.samples->Release();
		}
		return binding.samples.get();
	}
}
