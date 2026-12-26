#pragma once

#include <Animation/Skeleton.h>
#include <vector>

namespace YAPT
{
	class CAnimationClip;

	//what the animators play: a clip as evenly spaced samples of its animated bones, the last one at the end of the clip
	class BoundClip
	{
	public:
		static constexpr double SAMPLES_PER_SECOND = 60.0;

		BoundClip();

		bool isReserved() const { return m_sampleCount > 0; }
		//all of the memory
		void reserve(const CAnimationClip& clip);
		//in a job, after reserve
		void convert(const CAnimationClip& clip);

		//replaces the transforms of the animated bones. time: within the clip
		void sample(double time, BoneTransform* pose) const;

	private:
		template<typename T>
		struct Tracks
		{
			std::vector<uint32_t> bones;
			std::vector<T> samples; //of all bones, one time after the other
		};

		size_t m_sampleCount;
		double m_samplesPerSecond;
		Tracks<quatp> m_rotations;
		Tracks<vec3p> m_translations;
		Tracks<vec3p> m_scales;
	};
}
