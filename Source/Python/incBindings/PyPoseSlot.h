#pragma once
#include <PyBindingsCommon.h>
#include <pybind11/numpy.h>
#include <Renderer/PoseSlot.h>
#include <Common/RCObjectPtr.h>
#include <memory>
#include <vector>

namespace YAPT
{
	class PyMesh;
	class PyPoseSlot
	{
	public:
		DECLARE_BINDING_CLASS(PyPoseSlot);

		PyPoseSlot(PoseSlot* slot, const std::vector<std::shared_ptr<PyMesh>>& meshes);
		~PyPoseSlot();

		//(joint count, 3, 4): the rows of one matrix per joint
		void setPose(const pybind11::array_t<float, pybind11::array::c_style | pybind11::array::forcecast>& jointMatrices, const vec3p& boundsMin, const vec3p& boundsMax);

		std::vector<std::shared_ptr<PyMesh>> getMeshes() const { return m_meshes; }
		size_t getJointCount() const { return m_slot->getJointCount(); }
		PoseSlot* getPoseSlot() { return m_slot.get(); }

	private:
		RCObjectPtr<PoseSlot> m_slot;
		std::vector<std::shared_ptr<PyMesh>> m_meshes;
	};
}
