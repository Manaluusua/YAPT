#pragma once 

#include <Scene/Scene.h>
#include <Scene/Impl/RefreshQueue.h>
#include <Common/RCObjectPtr.h>
#include <unordered_set>
namespace YAPT
{
	class Camera;
	class CRenderableObject;
	class CLightObject;
	class CScene : public Scene
	{
	public:
		CScene();
		virtual bool initialize(Renderer* renderer);
		virtual void update(const SceneUpdateParameters& update) final;
		virtual Camera* getMainCamera() final;
		virtual RenderableObject* createRenderableObject() final;
		virtual SceneObject* createSceneObject() final;
		virtual LightObject* createLightObject(LightType type) final;

		virtual void addSceneListener(SceneListener* l) final;
		virtual void removeSceneListener(SceneListener* l) final;

	protected:
		Renderer* m_renderer;
		RCObjectPtr<Camera> m_defaultCamera;
		RCObjectPtr<RefreshQueue<CRenderableObject>> m_dirtyRenderables;
		RCObjectPtr<RefreshQueue<CLightObject>> m_dirtyLights;
		std::unordered_set<SceneListener*> m_listeners;

		virtual ~CScene();
	};
}