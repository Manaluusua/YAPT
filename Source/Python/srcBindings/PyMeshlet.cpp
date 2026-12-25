#include <PyMeshlet.h>
#include <pybind11/stl.h>

namespace YAPT
{
	DEFINE_BINDING_CLASS(PyMeshletBuildResult);

	PyMeshletBuildResult::PyMeshletBuildResult(MeshletBuildResult* result)
		:m_result(result)
	{
	}

	pybind11::memoryview PyMeshletBuildResult::getIndices() const
	{
		const size_t bytes = m_result->getIndexCount() * (m_result->uses16BitIndices() ? 2 : 4);
		return pybind11::memoryview::from_memory(m_result->getIndices(), pybind11::ssize_t(bytes));
	}

	pybind11::memoryview PyMeshletBuildResult::getMeshlets() const
	{
		const size_t bytes = m_result->getMeshletCount() * sizeof(MeshletDefinition);
		return pybind11::memoryview::from_memory(m_result->getMeshlets(), pybind11::ssize_t(bytes));
	}

	std::tuple<vec3p, vec3p> PyMeshletBuildResult::getBounds() const
	{
		return std::make_tuple(m_result->getBoundsMin(), m_result->getBoundsMax());
	}

	BINDING_FUNC(PyMeshletBuildResult, m)
	{
		// The memoryviews point into the result, keep the result alive while using them.
		pybind11::class_<PyMeshletBuildResult, std::shared_ptr<PyMeshletBuildResult>>(m, "MeshletBuildResult")
			.def("getIndexCount", &PyMeshletBuildResult::getIndexCount)
			.def("uses16BitIndices", &PyMeshletBuildResult::uses16BitIndices)
			.def("getMeshletCount", &PyMeshletBuildResult::getMeshletCount)
			.def("getIndices", &PyMeshletBuildResult::getIndices)
			.def("getMeshlets", &PyMeshletBuildResult::getMeshlets)
			.def("getBounds", &PyMeshletBuildResult::getBounds);
	}
}
