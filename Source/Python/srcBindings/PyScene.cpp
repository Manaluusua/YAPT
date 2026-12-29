#pragma once
#include <PyScene.h>
#include <Animation/AnimationSystem.h>
#include <Animation/Retargeting.h>
#include <Common/Vector.h>
#include <Scene/Scene.h>
#include <PyRenderer.h>
#include <PyCamera.h>
#include <PyRenderObject.h>
#include <PyLight.h>
#include <PyCharacterObject.h>

namespace YAPT
{
	DEFINE_BINDING_CLASS(PyScene)
	PyScene::PyScene()
		:m_scene(nullptr)
	{

	}
	PyScene::~PyScene()
	{
		shutdown();
	}

	void PyScene::init(PyRenderer* renderer)
	{
		if (m_scene)
		{
			shutdown();
		}
		m_scene = createScene();
		m_scene->initialize(renderer->getRenderer());
		m_elapsedTime = 0;
	}
	void PyScene::shutdown()
	{
		if (m_scene)
		{
			destroyScene(m_scene);
		}
		m_scene = nullptr;
	}

	void PyScene::update(float deltaTime)
	{
		m_elapsedTime += deltaTime;
		SceneUpdateParameters params
		{
			m_elapsedTime,
			deltaTime
		};
		m_scene->update(params);
	}

	PyRenderObject* PyScene::createRenderObject(const char* name)
	{
		RenderableObject* obj = m_scene->createRenderableObject();
		PyRenderObject* pyObj = new PyRenderObject(name, obj);
		obj->Release();
		return pyObj;
	}

	PySceneObject* PyScene::createSceneObject(const char* name)
	{
		SceneObject* obj = m_scene->createSceneObject();
		PySceneObject* pyObj = new PySceneObject(name, obj);
		obj->Release();
		return pyObj;
	}

	PyLight* PyScene::createLight(const char* name, LightType type)
	{
		LightObject* obj = m_scene->createLightObject(type);
		PyLight* pyObj = new PyLight(name, obj);
		obj->Release();
		return pyObj;
	}

	PyCharacterObject* PyScene::createCharacterObject(const char* name, const PyCharacterDefinition& definition)
	{
		CharacterObject* obj = m_scene->createCharacterObject(definition.getDefinition());
		PyCharacterObject* pyObj = new PyCharacterObject(name, obj, definition, m_scene->getAnimationSystem());
		obj->Release();
		return pyObj;
	}

	PyCamera* PyScene::getMainCamera()
	{
		return new PyCamera(m_scene->getMainCamera());
	}

	void PyScene::setAnimationTime(double seconds)
	{
		m_scene->getAnimationSystem()->setTime(seconds);
	}

	void PyScene::stepAnimation(double seconds)
	{
		m_scene->getAnimationSystem()->step(seconds);
	}

	double PyScene::getAnimationTime() const
	{
		return m_scene->getAnimationSystem()->getTime();
	}

	std::shared_ptr<PySkinningGroup> PyScene::createSkinningGroup(uint32_t maxUniquePoses, float updateRate, float minUpdateRate, float fullRateScreenSize, float speedTolerance)
	{
		if (updateRate < 0.f || minUpdateRate < 0.f || fullRateScreenSize < 0.f)
		{
			throw pybind11::value_error("the rates and the screen size of a skinning group can't be negative");
		}
		SkinningGroupSettings settings;
		settings.maxUniquePoses = maxUniquePoses;
		settings.updateRate = updateRate;
		settings.minUpdateRate = minUpdateRate;
		settings.fullRateScreenSize = fullRateScreenSize;
		settings.speedTolerance = speedTolerance;
		return PySkinningGroup::create(m_scene->getAnimationSystem(), settings);
	}

	void PyScene::setRetargetSettings(const PySkeleton& source, const PySkeleton& target, const std::map<std::string, std::optional<std::string>>& bones,
		const std::vector<std::string>& movingBones, std::optional<float> turn)
	{
		const auto getBone = [](const PySkeleton& skeleton, const std::string& name)
		{
			if (skeleton.getSkeleton()->findBone(name.c_str()) == INVALID_BONE)
			{
				throw pybind11::value_error(std::string("skeleton ") + skeleton.getName() + " has no bone " + name);
			}
			return name.c_str();
		};
		Vector<BoneOverride> overrides;
		for (const auto& [targetBone, sourceBone] : bones)
		{
			overrides.push_back({ getBone(target, targetBone), sourceBone.has_value() ? getBone(source, *sourceBone) : nullptr });
		}
		Vector<const char*> movingBoneNames;
		for (const std::string& bone : movingBones)
		{
			movingBoneNames.push_back(getBone(target, bone));
		}

		RetargetSettings settings;
		settings.overrides = overrides.data();
		settings.overrideCount = overrides.size();
		settings.movingBones = movingBoneNames.data();
		settings.movingBoneCount = movingBoneNames.size();
		settings.findTurn = !turn.has_value();
		settings.turn = glm::radians(turn.value_or(0.f));
		if (!m_scene->getAnimationSystem()->setRetargetSettings(source.getSkeleton(), target.getSkeleton(), settings))
		{
			throw pybind11::value_error(std::string("skeletons ") + source.getName() + " and " + target.getName() + " are equal, their clips are played as they are");
		}
	}

	PyRetargetReport PyScene::getRetargetReport(const PySkeleton& source, const PySkeleton& target) const
	{
		return PyRetargetReport(m_scene->getAnimationSystem(), source.getSkeleton(), target.getSkeleton());
	}

	BINDING_FUNC(PyScene, m)
	{
		pybind11::class_<PyScene>(m, "Scene")
			.def(pybind11::init<>())
			.def("init", &PyScene::init)
			.def("shutdown", &PyScene::shutdown)
			.def("update", &PyScene::update)
			.def("createRenderObject", &PyScene::createRenderObject)
			.def("createSceneObject", &PyScene::createSceneObject)
			.def("createLight", &PyScene::createLight)
			.def("createCharacterObject", &PyScene::createCharacterObject)
			.def("getMainCamera", &PyScene::getMainCamera)
			.def("setAnimationTime", &PyScene::setAnimationTime)
			.def("stepAnimation", &PyScene::stepAnimation)
			.def("getAnimationTime", &PyScene::getAnimationTime)
			.def("createSkinningGroup", &PyScene::createSkinningGroup, pybind11::arg("maxUniquePoses") = SkinningGroupSettings().maxUniquePoses, pybind11::arg("updateRate") = SkinningGroupSettings().updateRate,
				pybind11::arg("minUpdateRate") = SkinningGroupSettings().minUpdateRate, pybind11::arg("fullRateScreenSize") = SkinningGroupSettings().fullRateScreenSize, pybind11::arg("speedTolerance") = SkinningGroupSettings().speedTolerance)
			.def("setRetargetSettings", &PyScene::setRetargetSettings, pybind11::arg("source"), pybind11::arg("target"), pybind11::arg("bones") = std::map<std::string, std::optional<std::string>>(),
				pybind11::arg("movingBones") = std::vector<std::string>(), pybind11::arg("turn") = pybind11::none())
			.def("getRetargetReport", &PyScene::getRetargetReport, pybind11::arg("source"), pybind11::arg("target"));
	}
}