#pragma once
#include <PyBindingsCommon.h>
#include <Renderer/Meshlet.h>
#include <Common/RCObjectPtr.h>
#include <tuple>

namespace YAPT
{
	class PyMeshletBuildResult
	{
	public:
		DECLARE_BINDING_CLASS(PyMeshletBuildResult);

		explicit PyMeshletBuildResult(MeshletBuildResult* result);

		size_t getIndexCount() const { return m_result->getIndexCount(); }
		bool uses16BitIndices() const { return m_result->uses16BitIndices(); }
		size_t getMeshletCount() const { return m_result->getMeshletCount(); }
		pybind11::memoryview getIndices() const;
		pybind11::memoryview getMeshlets() const;
		std::tuple<vec3p, vec3p> getBounds() const;

		MeshletBuildResult* getResult() const { return m_result.get(); }

	private:
		RCObjectPtr<MeshletBuildResult> m_result;
	};
}
