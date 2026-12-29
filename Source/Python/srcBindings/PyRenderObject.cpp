#include <PyRenderObject.h>
#include <pybind11/stl.h>
#include <Renderer/RenderObject.h>
#include <Common/Vector.h>



namespace YAPT
{
	DEFINE_BINDING_CLASS_WITH_BASE(PyRenderObject, PySceneObject);

	PyRenderObject::PyRenderObject(const char* name, RenderableObject* obj)
		:PySceneObject(name, obj)
	{

	}
	PyRenderObject::~PyRenderObject()
	{

	}

	void PyRenderObject::setMesh(std::shared_ptr<PyMesh> mesh)
	{
		m_mesh = mesh;
		getRenderable()->setMesh(m_mesh->getMesh());
	}

	void PyRenderObject::setPoseSlot(std::shared_ptr<PyPoseSlot> slot)
	{
		m_poseSlot = slot;
		getRenderable()->setPoseSlot(slot ? slot->getPoseSlot() : nullptr);
	}

	void PyRenderObject::setMaterials(std::vector<std::shared_ptr<PyMaterial>> materials)
	{
		Vector<Material*> mat;
		mat.resize(materials.size());
		for (size_t i = 0; i < materials.size(); ++i)
		{
			mat[i] = materials[i]->getMaterial();
		}

		getRenderable()->setMaterials(mat.data(), mat.size());
		m_materials = materials;
	}

	void PyRenderObject::setMaterial(std::shared_ptr<PyMaterial> material, size_t materialIndex)
	{
		getRenderable()->setMaterial(material->getMaterial(), materialIndex);

		if (m_materials.size() <= materialIndex)
		{
			m_materials.resize(materialIndex + 1, nullptr);
		}

		m_materials[materialIndex] = material;
	}

	std::vector<std::shared_ptr<PyMaterial>> PyRenderObject::getMaterials()
	{
		return m_materials;
	}
	std::shared_ptr<PyMesh> PyRenderObject::getMesh()
	{
		return m_mesh;
	}

	std::shared_ptr<PyPoseSlot> PyRenderObject::getPoseSlot()
	{
		return m_poseSlot;
	}


	BINDING_FUNC(PyRenderObject, m)
	{
		auto renderObject = pybind11::class_<PyRenderObject, PySceneObject>(m, "RenderObject");
		renderObject.def("setMesh", &PyRenderObject::setMesh)
			.def("setPoseSlot", &PyRenderObject::setPoseSlot, pybind11::arg("slot").none(true))
			.def("getPoseSlot", &PyRenderObject::getPoseSlot)
			.def("setMaterial", &PyRenderObject::setMaterial)
			.def("setMaterials", &PyRenderObject::setMaterials)
			.def("getMaterials", &PyRenderObject::getMaterials)
			.def("getMesh", &PyRenderObject::getMesh)
			.def("setFlags", &PyRenderObject::setFlags)
			.def("getFlags", &PyRenderObject::getFlags);

		renderObject.attr("FLAG_CAST_SHADOW") = RENDEROBJECT_FLAG_CAST_SHADOW;
		renderObject.attr("FLAG_SHADOW_ALWAYS_INVALIDATE") = RENDEROBJECT_FLAG_SHADOW_ALWAYS_INVALIDATE;
		renderObject.attr("FLAGS_DEFAULT") = RENDEROBJECT_FLAGS_DEFAULT;
	}
}