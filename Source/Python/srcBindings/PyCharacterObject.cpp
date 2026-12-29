#include <PyCharacterObject.h>
#include <pybind11/stl.h>

namespace YAPT
{
	std::shared_ptr<PyCharacterDefinition> PyCharacterDefinition::create(const PySkeleton& skeleton, const std::vector<std::shared_ptr<PySkin>>& skins, const std::vector<Part>& parts)
	{
		Vector<Skin*> nativeSkins;
		for (const std::shared_ptr<PySkin>& skin : skins)
		{
			nativeSkins.push_back(skin->getSkin());
		}
		Vector<CharacterPart> nativeParts;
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

	std::shared_ptr<PyBoneMask> PyBoneMask::create(const PyCharacterDefinition& definition, const std::vector<std::string>& boneNames, const std::optional<std::vector<float>>& weights)
	{
		if (weights.has_value() && weights->size() != boneNames.size())
		{
			throw pybind11::value_error("a bone mask needs a weight for every name");
		}
		Vector<const char*> names;
		for (const std::string& name : boneNames)
		{
			names.push_back(name.c_str());
		}
		BoneMask* mask = createBoneMask(definition.getDefinition()->getSkeleton(), names.data(), weights.has_value() ? weights->data() : nullptr, names.size());
		if (mask == nullptr)
		{
			throw pybind11::value_error("the skeleton doesn't have all bones of the mask, the log has the name");
		}
		std::shared_ptr<PyBoneMask> wrapper = std::make_shared<PyBoneMask>();
		wrapper->m_mask = mask;
		mask->Release();
		return wrapper;
	}

	DEFINE_BINDING_CLASS_WITH_BASE(PyCharacterObject, PySceneObject);

	PyCharacterObject::PyCharacterObject(const char* name, CharacterObject* obj, const PyCharacterDefinition& definition, AnimationSystem* animations)
		:PySceneObject(name, obj),
		m_animations(animations),
		m_clips(1)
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

	void PyCharacterObject::play(Clip clip, bool loop, float speed, float startTime, float fadeDuration, uint32_t layer, bool holdAtEnd, Clip referenceClip, float referenceTime)
	{
		if (clip)
		{
			playMix({ clip }, { 1.f }, std::nullopt, loop, speed, startTime, fadeDuration, layer, holdAtEnd, referenceClip, referenceTime);
		}
		else
		{
			stopLayer(layer, fadeDuration);
		}
	}

	void PyCharacterObject::playMix(const std::vector<Clip>& clips, const std::vector<float>& weights, const std::optional<std::vector<float>>& phaseOffsets,
		bool loop, float speed, float startTime, float fadeDuration, uint32_t layer, bool holdAtEnd, Clip referenceClip, float referenceTime)
	{
		if (clips.empty() || weights.size() != clips.size() || (phaseOffsets.has_value() && phaseOffsets->size() != clips.size()))
		{
			throw pybind11::value_error("a mix needs clips, and a weight and phase offset for each of them");
		}
		Vector<MixEntry> entries;
		for (size_t i = 0; i < clips.size(); ++i)
		{
			if (!clips[i])
			{
				throw pybind11::value_error("a mix has a clip that is None");
			}
			entries.push_back({ clips[i]->getClip(), weights[i], phaseOffsets.has_value() ? (*phaseOffsets)[i] : 0.f });
		}

		PlaySettings settings;
		settings.loop = loop;
		settings.speed = speed;
		settings.startTime = startTime;
		settings.fadeDuration = fadeDuration;
		settings.holdAtEnd = holdAtEnd;
		settings.referenceClip = referenceClip ? referenceClip->getClip() : nullptr;
		settings.referenceTime = referenceTime;
		if (!getAnimator(layer)->playMix(entries.data(), entries.size(), settings, layer))
		{
			throw pybind11::value_error(std::string(getName()) + " can't play this. A clip is made for a skeleton without any bones in common, or all weights are 0. The log has the reason");
		}
		m_clips[layer] = clips;

		for (const Clip& clip : clips)
		{
			PyRetargetReport::printOnce(m_animations.get(), clip->getClip()->getSkeleton(), getAnimator()->getSkeleton());
		}
	}

	void PyCharacterObject::setMixWeights(const std::vector<float>& weights, float fadeDuration, uint32_t layer)
	{
		if (getAnimator(layer)->getClipCount(layer) != weights.size())
		{
			throw pybind11::value_error("the layer plays " + std::to_string(getAnimator()->getClipCount(layer)) + " clips, not " + std::to_string(weights.size()));
		}
		getAnimator()->setMixWeights(weights.data(), weights.size(), fadeDuration, layer);
	}

	std::vector<PyCharacterObject::Clip> PyCharacterObject::getClips(uint32_t layer) const
	{
		getAnimator(layer);
		return m_clips[layer];
	}

	uint32_t PyCharacterObject::addLayer(LayerMode mode, const PyBoneMask* mask, float weight)
	{
		const uint32_t layer = getAnimator()->addLayer(mode, mask != nullptr ? mask->getMask() : nullptr, weight);
		if (layer == Animator::INVALID_LAYER)
		{
			throw pybind11::value_error(std::string("the bone mask is not made for the skeleton of ") + getName());
		}
		m_clips.emplace_back();
		return layer;
	}

	void PyCharacterObject::setLayerWeight(uint32_t layer, float weight, float fadeDuration)
	{
		if (layer == 0)
		{
			throw pybind11::value_error("the base layer has no weight");
		}
		getAnimator(layer)->setLayerWeight(layer, weight, fadeDuration);
	}

	void PyCharacterObject::stopLayer(uint32_t layer, float fadeDuration)
	{
		getAnimator(layer)->stopLayer(layer, fadeDuration);
		m_clips[layer].clear();
	}

	Animator* PyCharacterObject::getAnimator(uint32_t layer) const
	{
		Animator* animator = getAnimator();
		if (layer >= animator->getLayerCount())
		{
			throw pybind11::index_error(std::string(getName()) + " has no layer " + std::to_string(layer));
		}
		return animator;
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

		pybind11::enum_<LayerMode>(m, "LayerMode")
			.value("OVERRIDE", LayerMode::OVERRIDE)
			.value("ADDITIVE", LayerMode::ADDITIVE);

		pybind11::class_<PyCharacterDefinition, std::shared_ptr<PyCharacterDefinition>>(m, "CharacterDefinition")
			.def(pybind11::init(&PyCharacterDefinition::create), pybind11::arg("skeleton"), pybind11::arg("skins"), pybind11::arg("parts"))
			.def("getSkeleton", &PyCharacterDefinition::getSkeleton);

		pybind11::class_<PyBoneMask, std::shared_ptr<PyBoneMask>>(m, "BoneMask")
			.def(pybind11::init(&PyBoneMask::create), pybind11::arg("definition"), pybind11::arg("boneNames"), pybind11::arg("weights") = pybind11::none());

		pybind11::class_<PyCharacterObject, PySceneObject>(m, "CharacterObject")
			.def("getParts", &PyCharacterObject::getParts, pybind11::return_value_policy::reference_internal)
			.def("play", &PyCharacterObject::play, pybind11::arg("clip").none(true), pybind11::arg("loop") = true, pybind11::arg("speed") = 1.f, pybind11::arg("startTime") = 0.f, pybind11::arg("fadeDuration") = 0.f,
				pybind11::arg("layer") = 0, pybind11::arg("holdAtEnd") = false, pybind11::arg("referenceClip") = pybind11::none(), pybind11::arg("referenceTime") = 0.f)
			.def("playMix", &PyCharacterObject::playMix, pybind11::arg("clips"), pybind11::arg("weights"), pybind11::arg("phaseOffsets") = pybind11::none(),
				pybind11::arg("loop") = true, pybind11::arg("speed") = 1.f, pybind11::arg("startTime") = 0.f, pybind11::arg("fadeDuration") = 0.f,
				pybind11::arg("layer") = 0, pybind11::arg("holdAtEnd") = false, pybind11::arg("referenceClip") = pybind11::none(), pybind11::arg("referenceTime") = 0.f)
			.def("setMixWeights", &PyCharacterObject::setMixWeights, pybind11::arg("weights"), pybind11::arg("fadeDuration") = 0.f, pybind11::arg("layer") = 0)
			.def("getClips", &PyCharacterObject::getClips, pybind11::arg("layer") = 0)
			.def("setTime", &PyCharacterObject::setTime, pybind11::arg("seconds"), pybind11::arg("layer") = 0)
			.def("getTime", &PyCharacterObject::getTime, pybind11::arg("layer") = 0)
			.def("setSpeed", &PyCharacterObject::setSpeed, pybind11::arg("speed"), pybind11::arg("layer") = 0)
			.def("getSpeed", &PyCharacterObject::getSpeed, pybind11::arg("layer") = 0)
			.def("addLayer", &PyCharacterObject::addLayer, pybind11::arg("mode") = LayerMode::OVERRIDE, pybind11::arg("mask") = nullptr, pybind11::arg("weight") = 1.f)
			.def("getLayerCount", &PyCharacterObject::getLayerCount)
			.def("setLayerWeight", &PyCharacterObject::setLayerWeight, pybind11::arg("layer"), pybind11::arg("weight"), pybind11::arg("fadeDuration") = 0.f)
			.def("stopLayer", &PyCharacterObject::stopLayer, pybind11::arg("layer"), pybind11::arg("fadeDuration") = 0.f)
			.def("setRootMotion", &PyCharacterObject::setRootMotion, pybind11::arg("mode"), pybind11::arg("turning") = false, pybind11::arg("bone") = pybind11::none())
			.def("setSkinningGroup", &PyCharacterObject::setSkinningGroup, pybind11::arg("group").none(true));
	}
}
