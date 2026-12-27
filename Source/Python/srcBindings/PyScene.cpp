#pragma once
#include <PyScene.h>
#include <Animation/AnimationSystem.h>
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
		PyCharacterObject* pyObj = new PyCharacterObject(name, obj, definition);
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
			.def("getAnimationTime", &PyScene::getAnimationTime);
	}
}