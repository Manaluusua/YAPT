#pragma once

#include <Animation/Retargeter.h>
#include <Animation/RootMotion.h>
#include <Animation/Skeleton.h>
#include <Common/RCObject.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <map>
#include <utility>

namespace YAPT
{
	class CAnimationClip;
	class CSkeleton;
	struct LayerBone;

	//What the animators play: a clip as evenly spaced samples of its animated bones, the last one at the end of the clip.
	//Made for one skeleton and all that are equal to it, never changed once it is converted
	class BoundClip final : public RCObject
	{
	public:
		static constexpr double SAMPLES_PER_SECOND = 60.0;

		BoundClip();

		bool isReserved() const { return m_sampleCount > 0; }
		//all of the memory
		void reserve(const CAnimationClip& clip);
		//in a job, after reserve
		void convert(const CAnimationClip& clip);

		//the same for the skeleton that is the target of the retargeter
		void reserveRetargeted(const CAnimationClip& clip, const Retargeter& retargeter);
		void convertRetargeted(const CAnimationClip& clip, const Retargeter& retargeter, Retargeter::Scratch& scratch);

		//the same for the difference between a clip and a pose of the reference, for additive layers. Rotations are relative to the
		//reference, translations and scales are subtracted
		void reserveDifference(const BoundClip& clip, const CSkeleton& skeleton);
		void convertDifference(const BoundClip& clip, const BoundClip& reference, double referenceTime);

		//cached here, not reserved yet when it is new. From the reference at a time in seconds
		BoundClip* getDifference(const BoundClip& reference, float time);

		size_t getSampleCount() const { return m_sampleCount; }
		double getSamplesPerSecond() const { return m_samplesPerSecond; }
		//replaces the transforms of the animated bones. time: within the clip
		void sample(double time, BoneTransform* pose) const;
		void addTo(LayerBone* bones, double time, float weight) const;

		//made by the first call, so not for jobs. bone INVALID_BONE: the topmost one that the clip moves, nullptr when there is none
		const RootMotionTrack* getRootMotionTrack(const CSkeleton& skeleton, uint32_t bone);

	protected:
		virtual ~BoundClip() {}

	private:
		template<typename T>
		struct Tracks
		{
			Vector<uint32_t> bones;
			Vector<T> samples; //of all bones, one time after the other
		};

		template<typename RotationFunction, typename TranslationFunction, typename ScaleFunction>
		void visitTransforms(double time, const RotationFunction& onRotation, const TranslationFunction& onTranslation, const ScaleFunction& onScale) const;
		uint32_t findMovingBone(const CSkeleton& skeleton) const;
		void setLength(double duration);
		void reserveSamples();

		uint64_t m_id;
		size_t m_sampleCount;
		double m_samplesPerSecond;
		Tracks<quatp> m_rotations;
		Tracks<vec3p> m_translations;
		Tracks<vec3p> m_scales;
		Vector<BoneTransform> m_referencePose; //only for differences

		bool m_isMovingBoneKnown;
		uint32_t m_movingBone;
		std::map<uint32_t, RootMotionTrack> m_rootMotionTracks; //by bone
		std::map<std::pair<uint64_t, float>, RCObjectPtr<BoundClip>> m_differences; //by the id of the reference, which can be released before this
	};
}
