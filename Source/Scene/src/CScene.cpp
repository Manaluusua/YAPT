#include <Scene/Impl/CScene.h>
#include <Scene/Camera.h>
#include <Scene/Impl/CRenderableObject.h>
#include <Scene/Impl/CLightObject.h>
#include <Scene/CCharacterObject.h>
#include <Scene/CharacterManager.h>
#include <Renderer/Renderer.h>

namespace YAPT
{
	Scene* createScene()
	{
		return new CScene();
	}
	void destroyScene(Scene* scene)
	{
		delete scene;
	}

	CScene::CScene()
		:m_defaultCamera(new Camera()),
		m_dirtyRenderables(new RefreshQueue<CRenderableObject>()),
		m_dirtyLights(new RefreshQueue<CLightObject>())
	{
		m_dirtyRenderables->Release();
		m_dirtyLights->Release();
	}
	CScene::~CScene()
	{

	}

	bool CScene::initialize(Renderer* renderer)
	{
		m_renderer = renderer;
		m_characters = new CharacterManager(renderer);
		m_characters->Release();
		m_renderer->prepare();
		return true;
	}

	void CScene::update(const SceneUpdateParameters& update)
	{
		for (SceneListener* l : m_listeners)
		{
			l->beforeUpdate(update);
		}

		//gives pose slots to renderables, which the refresh passes on
		m_characters->update(update.timeSinceLastFrameInSeconds, *getMainCamera());

		m_dirtyRenderables->refreshAll();
		m_dirtyLights->refreshAll();

		Camera* cam = getMainCamera();
		RenderParameters renderParams;
		renderParams.view = cam->getViewMatrix();
		renderParams.projection = cam->getProjectionMatrix();
		renderParams.nearFar = vec2(cam->getNearPlane(), cam->getFarPlance());
		renderParams.frameDeltaInSeconds = update.timeSinceLastFrameInSeconds;
		m_renderer->render(renderParams);

		//this should be moved to where an actual update starts. For now we prepare right after render call
		m_renderer->prepare();
	}

	Camera* CScene::getMainCamera()
	{
		return m_defaultCamera.get();
	}

	RenderableObject* CScene::createRenderableObject()
	{
		return new CRenderableObject(m_renderer, m_dirtyRenderables.get());
	}
	SceneObject* CScene::createSceneObject()
	{
		return new SceneObject();
	}
	LightObject* CScene::createLightObject(LightType type)
	{
		return new CLightObject(m_renderer, m_dirtyLights.get(), type);
	}
	CharacterObject* CScene::createCharacterObject(CharacterDefinition* definition)
	{
		return new CCharacterObject(m_renderer, m_dirtyRenderables.get(), m_characters.get(), static_cast<CCharacterDefinition*>(definition));
	}

	AnimationSystem* CScene::getAnimationSystem()
	{
		return m_characters->getAnimationSystem();
	}

	void CScene::addSceneListener(SceneListener* l)
	{
		m_listeners.insert(l);
	}
	void CScene::removeSceneListener(SceneListener* l)
	{
		m_listeners.erase(l);
	}

}