#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/BoundClip.h>
#include <Animation/CSkeleton.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <map>
#include <string>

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

		//Converted by the first update that needs it. Another one after the settings of the retargeter changed. nullptr: for skeletons that are equal to the clip's
		BoundClip* getBoundClip(const Retargeter* retargeter);

	protected:
		virtual ~CAnimationClip() {}

	private:
		struct Binding
		{
			uint64_t version = 0;
			RCObjectPtr<BoundClip> samples;
		};

		std::string m_name;
		RCObjectPtr<CSkeleton> m_skeleton;
		float m_duration;
		Vector<AnimationChannelDefinition> m_channels; //times and values point into m_data
		Vector<float> m_data;
		std::map<uint64_t, Binding> m_boundClips; //by the id of the retargeter, 0 without one
	};
}
