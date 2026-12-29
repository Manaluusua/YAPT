#pragma once

#include <Animation/CBoneMask.h>
#include <Animation/Motion.h>
#include <Animation/PoseEvaluation.h>
#include <Common/Vector.h>

namespace YAPT
{
	//what a layer shows. Layers with equal keys show the same
	struct PoseKey
	{
		Bucket from; //that fades out, if any
		Bucket to;
		double fadeStart = 0.0;
		double fadeDuration = 0.0;

		bool isFade() const { return from.kind != 0; }
		bool operator==(const PoseKey& other) const
		{
			return from == other.from && to == other.to && fadeStart == other.fadeStart && fadeDuration == other.fadeDuration;
		}
	};

	//one layer of an animator: a motion, and another one that fades out
	class AnimationLayer
	{
	public:
		AnimationLayer(size_t boneCount, LayerMode mode, CBoneMask* mask, float weight);

		LayerMode getMode() const { return m_mode; }
		Motion& getMotion() { return m_motion; }
		const Motion& getMotion() const { return m_motion; }
		Motion& getPreviousMotion() { return m_previousMotion; }

		//while one motion fades into another one, both are partly visible
		bool isFading(double clock) const;
		const Fade& getFade() const { return m_fade; }
		//until then what was there before stays
		void delayFade(double start);
		//only the motion is visible from now on
		void skipFade(double clock);

		//whether it changes the pose below
		bool isVisible(double clock) const;
		//isVisible and getPoseKey return the same from now on
		bool hasSettled(double clock) const;
		//false when it is something that no other layer shows
		bool getPoseKey(double clock, PoseKey& key) const;

		//rootMotion: nullptr when it stays in the clips. Otherwise the clips have to be converted when the layer is fading
		void play(Motion&& motion, double fadeDuration, double clock, const RootMotionSource* rootMotion);
		void setWeight(float weight, double fadeDuration, double clock);

		//what snapshots have to be calculated from first, if anything. The clips are needed until then
		void takeSnapshotRecipe(PoseRecipe& recipe, Vector<RCObjectPtr<BoundClip>>& clips);
		void appendTo(PoseRecipe& recipe, double clock, const RootMotionSource* rootMotion) const;

		//from can't be after to
		GroundMotion calculateMovement(const RootMotionSource& source, double from, double to) const;
		//snapshots move on with the speed that the layer had
		void stopSnapshot() { m_snapshotVelocity = GroundMotion(); }

	private:
		void takeSnapshot(double clock, const RootMotionSource* rootMotion);
		void appendStep(PoseRecipe& recipe, double clock, const RootMotionSource* rootMotion, float weight, LayerBone* snapshot) const;
		static void appendSources(PoseRecipe& recipe, const Motion& motion, double clock, const RootMotionSource* rootMotion, float weight);

		size_t m_boneCount;
		LayerMode m_mode;
		RCObjectPtr<CBoneMask> m_mask;
		Fade m_weight;

		Motion m_motion;
		Fade m_fade; //of the motion, what was there before has the rest

		//what was there before, kept for when the clock is set back
		Motion m_previousMotion;
		//replaces the previous motion when a fade was interrupted
		bool m_fadesFromSnapshot;
		Vector<LayerBone> m_snapshot;
		GroundMotion m_snapshotVelocity; //per second
		PoseRecipe m_snapshotRecipe; //empty when the snapshot is up to date
		Vector<RCObjectPtr<BoundClip>> m_snapshotClips;
	};
}
