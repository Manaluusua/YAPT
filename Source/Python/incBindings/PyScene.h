#pragma once
#include <PyBindingsCommon.h>
#include <PyAnimation.h>
#include <Renderer/Light.h>

namespace YAPT
{
	class PyRenderer;
	class PyCamera;
	class Scene;
	class PyRenderObject;
	class PySceneObject;
	class PyLight;
	class PyCharacterDefinition;
	class PyCharacterObject;
	class PyScene
	{
	public:
		DECLARE_BINDING_CLASS(PyScene);
		PyScene();
		~PyScene();
		void init(PyRenderer* renderer);
		void shutdown();

		void update(float deltaTime);

		PyRenderObject* createRenderObject(const char* name);
		PySceneObject* createSceneObject(const char* name);
		PyLight* createLight(const char* name, LightType type);
		PyCharacterObject* createCharacterObject(const char* name, const PyCharacterDefinition& definition);
		
		PyCamera* getMainCamera();

		//the clock of all characters, in seconds
		void setAnimationTime(double seconds);
		void stepAnimation(double seconds);
		double getAnimationTime() const;

		std::shared_ptr<PySkinningGroup> createSkinningGroup(uint32_t maxUniquePoses, float updateRate, float minUpdateRate, float fullRateScreenSize, float speedTolerance);

		//See RetargetSettings. bones: the bone of the source for bones of the target, None: no match. turn in degrees, None: depends on where the legs are
		void setRetargetSettings(const PySkeleton& source, const PySkeleton& target, const std::map<std::string, std::optional<std::string>>& bones,
			const std::vector<std::string>& movingBones, std::optional<float> turn);
		PyRetargetReport getRetargetReport(const PySkeleton& source, const PySkeleton& target) const;

	private:
		Scene* m_scene;
		double m_elapsedTime;;
	};
}