#pragma once

#include <Animation/AnimationLayer.h>
#include <Animation/Animator.h>
#include <Animation/CAnimationClip.h>
#include <Animation/CSkeleton.h>
#include <Animation/CSkin.h>
#include <Animation/CSkinningGroup.h>
#include <Animation/PoseEvaluation.h>
#include <Animation/RootMotion.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <deque>

namespace YAPT
{
	class CAnimationSystem;

	class CAnimator final : public Animator
	{
	public:
		//What happened to the motion of the base layer since the last update, a later one includes the ones before
		enum class BaseChange : uint32_t
		{
			NONE,
			GOES_ON, //in another way, from where it is
			JUMPS, //also when nobody has seen the animator yet
			STARTS //after something else
		};

		CAnimator(CAnimationSystem* system, CSkeleton* skeleton, Skin* const* skins, size_t skinCount, const void* shareKey);

		virtual Skeleton* getSkeleton() const final { return m_skeleton.get(); }
		virtual size_t getSkinCount() const final { return m_skins.size(); }
		virtual Skin* getSkin(size_t index) const final;

		virtual bool play(AnimationClip* clip, const PlaySettings& settings, uint32_t layer) final;
		virtual bool playMix(const MixEntry* entries, size_t entryCount, const PlaySettings& settings, uint32_t layer) final;
		virtual void setMixWeights(const float* weights, size_t weightCount, float fadeDuration, uint32_t layer) final;
		virtual size_t getClipCount(uint32_t layer) const final { return getMotion(layer).getClips().size(); }
		virtual AnimationClip* getClip(size_t index, uint32_t layer) const final;

		virtual void setTime(float seconds, uint32_t layer) final;
		virtual float getTime(uint32_t layer) const final;
		virtual void setSpeed(float speed, uint32_t layer) final;
		virtual float getSpeed(uint32_t layer) const final { return float(getMotion(layer).getSpeed()); }

		virtual uint32_t addLayer(LayerMode mode, BoneMask* mask, float weight) final;
		virtual size_t getLayerCount() const final { return m_layers.size(); }
		virtual void setLayerWeight(uint32_t layer, float weight, float fadeDuration) final;
		virtual void stopLayer(uint32_t layer, float fadeDuration) final;

		virtual bool setRootMotion(const RootMotionSettings& settings) final;

		virtual void setSkinningGroup(SkinningGroup* group) final;
		virtual SkinningGroup* getSkinningGroup() const final { return m_group.get(); }
		virtual void setScreenSize(float size) final;

		const CSkeleton& getSkeletonInternal() const { return *m_skeleton; }
		const CSkin& getSkinInternal(size_t index) const { return *m_skins[index]; }
		const CSkinningGroup* getSkinningGroupInternal() const { return m_group.get(); }
		float getScreenSize() const { return m_screenSize; }
		size_t getVertexCount() const { return m_vertexCount; }

		//The following are for the update, when the clips are converted. The pose at the system's current time:
		void appendTo(PoseRecipe& recipe) const;
		//the snapshots that have to be calculated before the pose, if any. The clips are needed until then
		void takeSnapshotRecipe(PoseRecipe& recipe, Vector<RCObjectPtr<BoundClip>>& clips);
		//since the last call
		GroundMotion takeRootMotion();

		//When the settings for retargeting change: the first one before, the second one after it
		void settleRootMotion();
		void requestClips();

		//for the skinning group
		AnimationLayer& getBaseLayer() { return m_layers[BASE_LAYER]; }
		//false when it doesn't play a single clip. The speed is its own
		bool getKindKey(SkinningKind::Key& key) const;
		//above the base
		bool hasVisibleLayers(double clock) const;
		bool hasSettled(double clock) const;

		//owned by the system
		size_t _index;
		uint32_t _pose; //can be the one of other animators too
		bool _needsEvaluation; //also when the recipe is still the same
		BaseChange _baseChange;
		//owned by the group
		SkinningGroupMember _member;

	protected:
		virtual ~CAnimator() {}
		virtual void allReferencesReleased() final;

	private:
		static constexpr uint32_t BASE_LAYER = 0;

		const Motion& getMotion(uint32_t layer) const;
		//before a call changes how the layer goes on
		Motion& getMotionForChange(uint32_t layer, BaseChange change);
		void setChanged(uint32_t layer, BaseChange change);
		bool isPlayable(const AnimationClip* clip) const;
		BoundClip* requestSamples(const MotionClip& clip);
		//nullptr when the movement stays in the clips
		const RootMotionSource* getRootMotionSource(uint32_t layer) const;

		RCObjectPtr<CAnimationSystem> m_system;
		RCObjectPtr<CSkeleton> m_skeleton;
		Vector<RCObjectPtr<CSkin>> m_skins;
		size_t m_vertexCount; //of all skins
		const void* m_shareKey;
		float m_screenSize;
		RCObjectPtr<CSkinningGroup> m_group;

		std::deque<AnimationLayer> m_layers; //recipes point to their snapshots
		bool m_hasPlayed;

		RootMotionMode m_rootMotionMode;
		RootMotionSource m_rootMotionSource;
		GroundMotion m_rootMotion; //until m_rootMotionClock
		double m_rootMotionClock;
	};
}
