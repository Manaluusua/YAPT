#pragma once
#include <PyAnimation.h>
#include <PyBindingsCommon.h>
#include <PyMesh.h>
#include <PyRenderObject.h>
#include <PySceneObject.h>
#include <Animation/Animator.h>
#include <Animation/BoneMask.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <Scene/CharacterDefinition.h>
#include <Scene/CharacterObject.h>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace YAPT
{
	class PyCharacterDefinition
	{
	public:
		//a part is a mesh and the index of its skin
		typedef std::pair<std::shared_ptr<PyMesh>, uint32_t> Part;
		static std::shared_ptr<PyCharacterDefinition> create(const PySkeleton& skeleton, const std::vector<std::shared_ptr<PySkin>>& skins, const std::vector<Part>& parts);

		const std::vector<Part>& getParts() const { return m_parts; }
		CharacterDefinition* getDefinition() const { return m_definition.get(); }
		std::shared_ptr<PySkeleton> getSkeleton() const { return PySkeleton::wrapSkeleton(m_definition->getSkeleton()); }

	private:
		RCObjectPtr<CharacterDefinition> m_definition;
		std::vector<Part> m_parts;
	};

	class PyBoneMask
	{
	public:
		//weights None: 1 for every name
		static std::shared_ptr<PyBoneMask> create(const PyCharacterDefinition& definition, const std::vector<std::string>& boneNames, const std::optional<std::vector<float>>& weights);

		BoneMask* getMask() const { return m_mask.get(); }

	private:
		RCObjectPtr<BoneMask> m_mask;
	};

	class PyCharacterObject : public PySceneObject
	{
	public:
		DECLARE_BINDING_CLASS(PyCharacterObject); //registers the other classes of this header too

		typedef std::shared_ptr<PyAnimationClip> Clip;

		PyCharacterObject(const char* name, CharacterObject* obj, const PyCharacterDefinition& definition, AnimationSystem* animations);
		PyCharacterObject(const PyCharacterObject&) = delete;

		std::vector<PyRenderObject*> getParts() const;

		//See PlaySettings and Animator. None: nothing, so the base layer shows the rest pose
		void play(Clip clip, bool loop, float speed, float startTime, float fadeDuration, uint32_t layer, bool holdAtEnd, Clip referenceClip, float referenceTime);
		void playMix(const std::vector<Clip>& clips, const std::vector<float>& weights, const std::optional<std::vector<float>>& phaseOffsets,
			bool loop, float speed, float startTime, float fadeDuration, uint32_t layer, bool holdAtEnd, Clip referenceClip, float referenceTime);
		void setMixWeights(const std::vector<float>& weights, float fadeDuration, uint32_t layer);
		std::vector<Clip> getClips(uint32_t layer) const;

		void setTime(float seconds, uint32_t layer) { getAnimator(layer)->setTime(seconds, layer); }
		float getTime(uint32_t layer) const { return getAnimator(layer)->getTime(layer); }
		void setSpeed(float speed, uint32_t layer) { getAnimator(layer)->setSpeed(speed, layer); }
		float getSpeed(uint32_t layer) const { return getAnimator(layer)->getSpeed(layer); }

		uint32_t addLayer(LayerMode mode, const PyBoneMask* mask, float weight);
		size_t getLayerCount() const { return getAnimator()->getLayerCount(); }
		void setLayerWeight(uint32_t layer, float weight, float fadeDuration);
		void stopLayer(uint32_t layer, float fadeDuration);

		void setRootMotion(RootMotionMode mode, bool turning, const std::optional<std::string>& bone);
		void setSkinningGroup(const PySkinningGroup* group) { getAnimator()->setSkinningGroup(group != nullptr ? group->getGroup() : nullptr); }

	private:
		CharacterObject* getCharacter() const { return static_cast<CharacterObject*>(getWrappedObject()); }
		Animator* getAnimator() const { return getCharacter()->getAnimator(); }
		//raises an error when it doesn't have the layer
		Animator* getAnimator(uint32_t layer) const;

		RCObjectPtr<AnimationSystem> m_animations;
		Vector<std::unique_ptr<PyRenderObject>> m_parts;
		Vector<std::vector<Clip>> m_clips; //by layer
	};
}
