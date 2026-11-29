#include <Renderer/Shared/SceneGpuData.h>

namespace YAPT
{
	SceneGpuData::SceneGpuData()
	{
	}

	SceneGpuData::~SceneGpuData()
	{
	}

	void SceneGpuData::init(CRenderer* renderer)
	{
		m_materials.init(renderer);
		m_meshes.init(renderer);
	}

	void SceneGpuData::update()
	{
		m_materials.update();
		m_meshes.update();
	}

	void SceneGpuData::shutdown()
	{
		m_materials.shutdown();
		m_meshes.shutdown();
	}

	BindlessMaterialManager* SceneGpuData::getMaterialManager()
	{
		return &m_materials;
	}

	BindlessMeshManager* SceneGpuData::getMeshManager()
	{
		return &m_meshes;
	}
}
