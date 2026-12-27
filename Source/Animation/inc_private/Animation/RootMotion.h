#pragma once

#include <Animation/Skeleton.h>
#include <vector>

namespace YAPT
{
	class BoundClip;
	class CSkeleton;

	//moves on the ground plane and turns around the up axis (y). As a transform: the turn first, then the translation
	struct GroundMotion
	{
		double x = 0.0;
		double z = 0.0;
		double angle = 0.0;
	};

	//b in the frame that a leads to
	GroundMotion operator*(const GroundMotion& a, const GroundMotion& b);
	GroundMotion invert(const GroundMotion& motion);
	//inverse(from) * to, exactly zero when they are the same
	GroundMotion getDifference(const GroundMotion& from, const GroundMotion& to);
	//count times in a row, also negative
	GroundMotion repeat(const GroundMotion& motion, double count);
	GroundMotion mix(const GroundMotion& a, const GroundMotion& b, double weight);

	//how a bone moves over the ground during a clip, with the samples of the clip
	class RootMotionTrack
	{
	public:
		RootMotionTrack(const BoundClip& clip, const CSkeleton& skeleton, uint32_t bone);

		//since the beginning of the clip. time: within the clip
		GroundMotion sample(double time, bool withTurning) const;
		//takes what sample returns out of a pose of the clip
		void removeFrom(BoneTransform* pose, double time, bool withTurning) const;

	private:
		std::vector<uint32_t> m_bones; //from the root to the one that moves
		double m_samplesPerSecond;
		std::vector<GroundMotion> m_samples; //position in model space, angle since the first one
	};
}
