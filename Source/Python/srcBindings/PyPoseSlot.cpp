#include <PyPoseSlot.h>
#include <PyMesh.h>
#include <pybind11/stl.h>

namespace YAPT
{
	DEFINE_BINDING_CLASS(PyPoseSlot);

	PyPoseSlot::PyPoseSlot(PoseSlot* slot, const std::vector<std::shared_ptr<PyMesh>>& meshes)
		:m_slot(slot),
		m_meshes(meshes)
	{

	}

	PyPoseSlot::~PyPoseSlot()
	{

	}

	void PyPoseSlot::setPose(const pybind11::array_t<float, pybind11::array::c_style | pybind11::array::forcecast>& jointMatrices, const vec3p& boundsMin, const vec3p& boundsMax)
	{
		if (jointMatrices.ndim() != 3 || size_t(jointMatrices.shape(0)) != getJointCount() || jointMatrices.shape(1) != 3 || jointMatrices.shape(2) != 4)
		{
			throw pybind11::value_error("the joint matrices need the shape (" + std::to_string(getJointCount()) + ", 3, 4)");
		}
		AABB bounds;
		bounds.min = boundsMin;
		bounds.max = boundsMax;
		m_slot->setPose(reinterpret_cast<const mat3x4p*>(jointMatrices.data()), getJointCount(), bounds);
	}

	BINDING_FUNC(PyPoseSlot, m)
	{
		pybind11::class_<PyPoseSlot, std::shared_ptr<PyPoseSlot>>(m, "PoseSlot")
			.def("setPose", &PyPoseSlot::setPose, pybind11::arg("joint_matrices"), pybind11::arg("bounds_min"), pybind11::arg("bounds_max"))
			.def("getMeshes", &PyPoseSlot::getMeshes)
			.def("getJointCount", &PyPoseSlot::getJointCount);
	}
}
