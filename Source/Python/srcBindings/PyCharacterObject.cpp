#include <PyCharacterObject.h>
#include <pybind11/stl.h>

namespace YAPT
{
	std::shared_ptr<PyCharacterDefinition> PyCharacterDefinition::create(const PySkeleton& skeleton, const std::vector<std::shared_ptr<PySkin>>& skins, const std::vector<Part>& parts)
	{
		std::vector<Skin*> nativeSkins;
		for (const std::shared_ptr<PySkin>& skin : skins)
		{
			nativeSkins.push_back(skin->getSkin());
		}
		std::vector<CharacterPart> nativeParts;
		for (const Part& part : parts)
		{
			nativeParts.push_back({ part.first->getMesh(), part.second });
		}

		CharacterDefinition* definition = createCharacterDefinition(skeleton.getSkeleton(), nativeSkins.data(), nativeSkins.size(), nativeParts.data(), nativeParts.size());
		if (definition == nullptr)
		{
			throw pybind11::value_error("couldn't create the character definition, the log has the reason");
		}
		std::shared_ptr<PyCharacterDefinition> wrapper = std::make_shared<PyCharacterDefinition>();
		wrapper->m_definition = definition;
		definition->Release();
		wrapper->m_parts = parts;
		return wrapper;
	}

	DEFINE_BINDING_CLASS_WITH_BASE(PyCharacterObject, PySceneObject);

	PyCharacterObject::PyCharacterObject(const char* name, CharacterObject* obj, const PyCharacterDefinition& definition)
		:PySceneObject(name, obj)
	{
		for (size_t i = 0; i < obj->getPartCount(); ++i)
		{
			const std::shared_ptr<PyMesh>& mesh = definition.getParts()[i].first;
			m_parts.push_back(std::make_unique<PyRenderObject>((std::string(name) + "_" + mesh->getName()).c_str(), obj->getPart(i)));
			m_parts.back()->setMesh(mesh);
		}
	}

	std::vector<PyRenderObject*> PyCharacterObject::getParts() const
	{
		std::vector<PyRenderObject*> parts;
		for (const std::unique_ptr<PyRenderObject>& part : m_parts)
		{
			parts.push_back(part.get());
		}
		return parts;
	}

	void PyCharacterObject::play(std::shared_ptr<PyAnimationClip> clip, bool loop, float speed, float startTime, float fadeDuration)
	{
		PlaySettings settings;
		settings.loop = loop;
		settings.speed = speed;
		settings.startTime = startTime;
		settings.fadeDuration = fadeDuration;
		AnimationClip* nativeClip = clip ? clip->getClip() : nullptr;
		getAnimator()->play(nativeClip, settings);
		if (getAnimator()->getClip() != nativeClip)
		{
			throw pybind11::value_error(std::string("clip ") + clip->getName() + " is made for a skeleton with other bones or another rest pose than that of " + getName());
		}
		m_clip = clip;
	}

	void PyCharacterObject::setRootMotion(RootMotionMode mode, bool turning, const std::optional<std::string>& bone)
	{
		RootMotionSettings settings;
		settings.mode = mode;
		settings.withTurning = turning;
		settings.boneName = bone.has_value() ? bone->c_str() : nullptr;
		if (!getAnimator()->setRootMotion(settings))
		{
			throw pybind11::value_error(std::string(getName()) + " has no bone " + *bone);
		}
	}

	BINDING_FUNC(PyCharacterObject, m)
	{
		pybind11::enum_<RootMotionMode>(m, "RootMotionMode")
			.value("KEEP", RootMotionMode::KEEP)
			.value("EXTRACT", RootMotionMode::EXTRACT)
			.value("REMOVE", RootMotionMode::REMOVE);

		pybind11::class_<PyCharacterDefinition, std::shared_ptr<PyCharacterDefinition>>(m, "CharacterDefinition")
			.def(pybind11::init(&PyCharacterDefinition::create), pybind11::arg("skeleton"), pybind11::arg("skins"), pybind11::arg("parts"));

		pybind11::class_<PyCharacterObject, PySceneObject>(m, "CharacterObject")
			.def("getParts", &PyCharacterObject::getParts, pybind11::return_value_policy::reference_internal)
			.def("play", &PyCharacterObject::play, pybind11::arg("clip").none(true), pybind11::arg("loop") = true, pybind11::arg("speed") = 1.f, pybind11::arg("startTime") = 0.f, pybind11::arg("fadeDuration") = 0.f)
			.def("getClip", &PyCharacterObject::getClip)
			.def("setTime", &PyCharacterObject::setTime)
			.def("getTime", &PyCharacterObject::getTime)
			.def("setSpeed", &PyCharacterObject::setSpeed)
			.def("getSpeed", &PyCharacterObject::getSpeed)
			.def("setRootMotion", &PyCharacterObject::setRootMotion, pybind11::arg("mode"), pybind11::arg("turning") = false, pybind11::arg("bone") = pybind11::none());
	}
}
