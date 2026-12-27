#pragma once

#include <Animation/RootMotion.h>
#include <Animation/Skeleton.h>
#include <map>
#include <vector>

namespace YAPT
{
	class CAnimationClip;
	class CSkeleton;
	struct LayerBone;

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

		//the same for the difference between a clip and a pose of the reference, for additive layers. Rotations are relative to the
		//reference, translations and scales are subtracted
		void reserveDifference(const BoundClip& clip, const CSkeleton& skeleton);
		void convertDifference(const BoundClip& clip, const BoundClip& reference, double referenceTime);

		size_t getSampleCount() const { return m_sampleCount; }
		double getSamplesPerSecond() const { return m_samplesPerSecond; }
		//replaces the transforms of the animated bones. time: within the clip
		void sample(double time, BoneTransform* pose) const;
		void addTo(LayerBone* bones, double time, float weight) const;

		//made by the first call, so not for jobs. bone INVALID_BONE: the topmost one that the clip moves, nullptr when there is none
		const RootMotionTrack* getRootMotionTrack(const CSkeleton& skeleton, uint32_t bone);

	private:
		template<typename T>
		struct Tracks
		{
			std::vector<uint32_t> bones;
			std::vector<T> samples; //of all bones, one time after the other
		};

		template<typename RotationFunction, typename TranslationFunction, typename ScaleFunction>
		void visitTransforms(double time, const RotationFunction& onRotation, const TranslationFunction& onTranslation, const ScaleFunction& onScale) const;
		uint32_t findMovingBone(const CSkeleton& skeleton) const;

		size_t m_sampleCount;
		double m_samplesPerSecond;
		Tracks<quatp> m_rotations;
		Tracks<vec3p> m_translations;
		Tracks<vec3p> m_scales;
		std::vector<BoneTransform> m_referencePose; //only for differences

		bool m_isMovingBoneKnown;
		uint32_t m_movingBone;
		std::map<uint32_t, RootMotionTrack> m_rootMotionTracks; //by bone
	};
}
