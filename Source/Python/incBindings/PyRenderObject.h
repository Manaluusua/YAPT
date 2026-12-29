#pragma once
#include <PyBindingsCommon.h>
#include <Scene/Scene.h>
#include <Scene/RenderableObject.h>
#include <PySceneObject.h>

#include <PyMesh.h>
#include <PyMaterial.h>
#include <PyPoseSlot.h>
#include <memory>
#include <vector>

namespace YAPT
{
	class PyMesh;
	class PyMaterial;
	class PyRenderObject : public PySceneObject
	{
	public:
		DECLARE_BINDING_CLASS(PyRenderObject);

		PyRenderObject(const char* name, RenderableObject* obj);
		~PyRenderObject();

		void setMesh(std::shared_ptr<PyMesh> mesh);
		void setPoseSlot(std::shared_ptr<PyPoseSlot> slot);
		void setMaterial(std::shared_ptr<PyMaterial> material, size_t materialIndex);
		void setMaterials(std::vector<std::shared_ptr<PyMaterial>> materials);

		std::vector<std::shared_ptr<PyMaterial>> getMaterials();
		std::shared_ptr<PyMesh> getMesh();
		std::shared_ptr<PyPoseSlot> getPoseSlot();

		void setFlags(uint32_t flags) { getRenderable()->setFlags(flags); }
		uint32_t getFlags() const { return static_cast<const RenderableObject*>(getWrappedObject())->getFlags(); }
		RenderableObject* getRenderable() { return static_cast<RenderableObject*>(getWrappedObject()); }

	private:
		std::shared_ptr<PyMesh> m_mesh;
		std::shared_ptr<PyPoseSlot> m_poseSlot;
		std::vector<std::shared_ptr<PyMaterial>> m_materials;
	};
}