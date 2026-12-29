#pragma once

#include <Common/RCObject.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	class AnimationClip;
	class BoneMask;
	class Skeleton;
	class Skin;
	class SkinningGroup;

	struct PlaySettings
	{
		bool loop = true; //otherwise the clip holds its last frame, or the first one when it plays backwards
		float speed = 1.f; //0 holds the pose, negative speeds play backwards
		float startTime = 0.f; //in seconds, within the clip
		//in seconds, what the layer showed before fades into the clip. The first clip of the base layer starts at once
		float fadeDuration = 0.f;
		//only for layers above the base: a clip that doesn't loop fades out at its end, as long as it fades in, unless this is set
		bool holdAtEnd = false;
		//Only for additive layers: the pose that counts as no change, at a time in seconds of this clip. nullptr: of the clip that is played.
		//The converted clip is kept for every reference and time, so they should not vary
		AnimationClip* referenceClip = nullptr;
		float referenceTime = 0.f;
	};

	struct MixEntry
	{
		AnimationClip* clip;
		float weight; //relative to the others
		float phaseOffset; //in loops, how far the clip is ahead. For clips that begin with another foot
	};

	enum class LayerMode : uint32_t
	{
		OVERRIDE, //replaces the pose below
		ADDITIVE //adds the difference between its clips and a reference pose to the pose below
	};

	//what happens to the movement of a clip on the ground plane (x and z)
	enum class RootMotionMode : uint32_t
	{
		KEEP, //the clip is played as it is
		EXTRACT, //the pose stays where the clip begins, and the movement is handed over in AnimationUpdateResult::rootMotions
		REMOVE //the pose stays where the clip begins
	};

	struct RootMotionSettings
	{
		RootMotionMode mode = RootMotionMode::KEEP;
		bool withTurning = false; //also what the clip turns around the up axis (y)
		//that carries everything that moves. nullptr: the topmost one that the clip moves
		const char* boneName = nullptr;
	};

	/**
		Plays clips on one skeleton, made by AnimationSystem::createAnimator. Shows the rest pose until something is played.
		Layers are put on top of each other, 0 is the base. Bones that the clips of a layer don't animate keep the pose below.
	*/
	class Animator : public RCObject
	{
	public:
		virtual Skeleton* getSkeleton() const = 0;
		virtual size_t getSkinCount() const = 0;
		virtual Skin* getSkin(size_t index) const = 0;

		//Clips of a skeleton with other bones or another rest pose are retargeted, see AnimationSystem::setRetargetSettings. When no bone has a match,
		//an error is logged and nothing changes. nullptr: nothing, so the base layer shows the rest pose
		virtual bool play(AnimationClip* clip, const PlaySettings& settings, uint32_t layer = 0) = 0;
		//Several clips at once, whose loops stay in step. All of them run at the average of their loops per second. At least one weight has to be above 0
		virtual bool playMix(const MixEntry* entries, size_t entryCount, const PlaySettings& settings, uint32_t layer = 0) = 0;
		//of the clips that the layer plays, one for each. Nothing changes when all of them are 0
		virtual void setMixWeights(const float* weights, size_t weightCount, float fadeDuration, uint32_t layer = 0) = 0;
		//how many clips the layer plays
		virtual size_t getClipCount(uint32_t layer = 0) const = 0;
		virtual AnimationClip* getClip(size_t index = 0, uint32_t layer = 0) const = 0;

		//in seconds, within the clip. For a mix within the first clip that is not only a pose
		virtual void setTime(float seconds, uint32_t layer = 0) = 0;
		virtual float getTime(uint32_t layer = 0) const = 0;
		//continues from the current time
		virtual void setSpeed(float speed, uint32_t layer = 0) = 0;
		virtual float getSpeed(uint32_t layer = 0) const = 0;

		static constexpr uint32_t INVALID_LAYER = uint32_t(-1);
		//On top of the others, plays nothing yet. mask nullptr: all bones. Returns the layer, INVALID_LAYER and a logged error when the mask is for another skeleton
		virtual uint32_t addLayer(LayerMode mode, BoneMask* mask, float weight) = 0;
		virtual size_t getLayerCount() const = 0;
		//from 0 to 1, not for the base layer
		virtual void setLayerWeight(uint32_t layer, float weight, float fadeDuration) = 0;
		//the same as playing nullptr
		virtual void stopLayer(uint32_t layer, float fadeDuration) = 0;

		//Of the base layer, the others never move the character. Acts at once, so set it before something is played. false and a logged error when the skeleton doesn't have the bone
		virtual bool setRootMotion(const RootMotionSettings& settings) = 0;

		//nullptr: always has a pose of its own, like at the beginning. The animator keeps a reference
		virtual void setSkinningGroup(SkinningGroup* group) = 0;
		virtual SkinningGroup* getSkinningGroup() const = 0;
		//The height on screen relative to the one of the screen, 0: not visible. Only used in a skinning group, where a shared pose has the largest size of its members. 1 at the beginning
		virtual void setScreenSize(float size) = 0;

	protected:
		virtual ~Animator() {}
	};
}
