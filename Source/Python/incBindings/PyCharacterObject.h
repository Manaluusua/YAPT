#pragma once
#include <PyAnimation.h>
#include <PyBindingsCommon.h>
#include <PyMesh.h>
#include <PyRenderObject.h>
#include <PySceneObject.h>
#include <Animation/Animator.h>
#include <Common/RCObjectPtr.h>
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

	private:
		RCObjectPtr<CharacterDefinition> m_definition;
		std::vector<Part> m_parts;
	};

	class PyCharacterObject : public PySceneObject
	{
	public:
		DECLARE_BINDING_CLASS(PyCharacterObject); //registers PyCharacterDefinition too

		PyCharacterObject(const char* name, CharacterObject* obj, const PyCharacterDefinition& definition);
		PyCharacterObject(const PyCharacterObject&) = delete;

		std::vector<PyRenderObject*> getParts() const;

		//None: the rest pose
		void play(std::shared_ptr<PyAnimationClip> clip, bool loop, float speed, float startTime, float fadeDuration);
		std::shared_ptr<PyAnimationClip> getClip() const { return m_clip; }

		void setTime(float seconds) { getAnimator()->setTime(seconds); }
		float getTime() const { return getAnimator()->getTime(); }
		void setSpeed(float speed) { getAnimator()->setSpeed(speed); }
		float getSpeed() const { return getAnimator()->getSpeed(); }

		void setRootMotion(RootMotionMode mode, bool turning, const std::optional<std::string>& bone);

	private:
		CharacterObject* getCharacter() const { return static_cast<CharacterObject*>(getWrappedObject()); }
		Animator* getAnimator() const { return getCharacter()->getAnimator(); }

		std::vector<std::unique_ptr<PyRenderObject>> m_parts;
		std::shared_ptr<PyAnimationClip> m_clip;
	};
}
