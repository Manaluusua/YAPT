#pragma once

#include <Common/RCObject.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	struct SkinningGroupSettings
	{
		//Of members that play the same clip in the same way. When there are more of them they share poses, until there are fewer than three quarters of this.
		//0: they never share
		uint32_t maxUniquePoses = 32;
		//How often a pose is evaluated per second, it is held in between. 0: in every update
		float updateRate = 0.f;
		//The rate falls to this one for members that are small on screen (Animator::setScreenSize), linearly below fullRateScreenSize.
		//It falls from 60 when updateRate is 0. 0: the size makes no difference
		float minUpdateRate = 0.f;
		float fullRateScreenSize = 0.25f;
		//Relative difference between speeds that still counts as the same. Members that share play at the same speed, which is off by half of this at most
		float speedTolerance = 0.1f;
	};

	/**
		Animators that may show the same pose when there are many of them, made by AnimationSystem::createSkinningGroup.
		A member that shares plays its clip at the nearest of a few evenly spaced times. Members with a mix or a visible layer have a pose of their own.
	*/
	class SkinningGroup : public RCObject
	{
	public:
		virtual const SkinningGroupSettings& getSettings() const = 0;
		virtual size_t getMemberCount() const = 0;

	protected:
		virtual ~SkinningGroup() {}
	};
}
