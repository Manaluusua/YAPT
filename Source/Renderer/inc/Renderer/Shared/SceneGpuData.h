#pragma once

#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>

namespace YAPT
{
	class CRenderer;

	//GPU copies of the scene shared by every pipeline, updated once per frame on the render thread before any pipeline prepares.
	//when the mesh or material version changes, entry indices may move and buffers may be reallocated, so data derived from them has to be rebuilt
	class SceneGpuData
	{
	public:
		SceneGpuData();
		~SceneGpuData();

		void init(CRenderer* renderer);
		void update();
		void shutdown();

		RENDERER_MODULE_INTERFACE BindlessMaterialManager* getMaterialManager();
		RENDERER_MODULE_INTERFACE BindlessMeshManager* getMeshManager();

	private:
		BindlessMaterialManager m_materials;
		BindlessMeshManager m_meshes;
	};
}
