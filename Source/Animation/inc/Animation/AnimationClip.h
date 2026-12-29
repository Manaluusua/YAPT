#pragma once

#include <Animation/CommonDefines.h>
#include <Common/RCObject.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	class Skeleton;

	enum class ChannelPath : uint32_t
	{
		TRANSLATION,
		ROTATION,
		SCALE
	};

	enum class ChannelInterpolation : uint32_t
	{
		STEP,
		LINEAR,
		CUBIC_SPLINE
	};

	struct AnimationChannelDefinition
	{
		uint32_t bone;
		ChannelPath path;
		ChannelInterpolation interpolation;
		const float* times; //in seconds, ascending
		const float* values; //three per key, rotations four (x, y, z, w). Cubic splines have an in tangent, a value and an out tangent per key
		size_t keyCount;
	};

	class AnimationClip : public RCObject
	{
	public:
		virtual const char* getName() const = 0;
		//the one the clip was made for
		virtual Skeleton* getSkeleton() const = 0;
		virtual float getDuration() const = 0;

	protected:
		virtual ~AnimationClip() {}
	};

	//everything is copied. Bones without a channel keep their rest transform. nullptr and a logged error when a channel is invalid
	ANIMATION_MODULE_INTERFACE AnimationClip* createAnimationClip(const char* name, Skeleton* sourceSkeleton, const AnimationChannelDefinition* channels, size_t channelCount, float durationInSeconds);
}
