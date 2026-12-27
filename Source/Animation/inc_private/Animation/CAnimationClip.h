#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/BoundClip.h>
#include <Animation/CSkeleton.h>
#include <Common/RCObjectPtr.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace YAPT
{
	class CAnimationClip final : public AnimationClip
	{
	public:
		CAnimationClip(const char* name, CSkeleton* skeleton, const AnimationChannelDefinition* channels, size_t channelCount, float duration);

		virtual const char* getName() const final { return m_name.c_str(); }
		virtual Skeleton* getSkeleton() const final { return m_skeleton.get(); }
		virtual float getDuration() const final { return m_duration; }

		size_t getChannelCount() const { return m_channels.size(); }
		const AnimationChannelDefinition& getChannel(size_t index) const { return m_channels[index]; }

		//the same for all skeletons that are equal to the clip's, converted by the first update that needs it
		BoundClip& getBoundClip() { return m_boundClip; }
		//from the reference at a time in seconds
		BoundClip& getDifference(const CAnimationClip& reference, float time) { return m_differences[{ reference.m_id, time }]; }

	protected:
		virtual ~CAnimationClip() {}

	private:
		uint64_t m_id;
		std::string m_name;
		RCObjectPtr<CSkeleton> m_skeleton;
		float m_duration;
		std::vector<AnimationChannelDefinition> m_channels; //times and values point into m_data
		std::vector<float> m_data;
		BoundClip m_boundClip;
		std::map<std::pair<uint64_t, float>, BoundClip> m_differences; //by the id of the reference, which can be released before this clip
	};
}
