#include <PyRenderPipeline.h>

namespace YAPT
{
	DEFINE_BINDING_CLASS(PyRenderPipeline)

	PyRenderPipeline::PyRenderPipeline(const RCObjectPtr<RenderPipeline>& pipeline, const char* typeName)
		:m_pipeline(pipeline),
		m_typeName(typeName)
	{
	}

	PyRenderPipeline::~PyRenderPipeline()
	{
		m_pipeline = nullptr;
	}

	BINDING_FUNC(PyRenderPipeline, m)
	{
		pybind11::class_<PyRenderPipeline, std::shared_ptr<PyRenderPipeline>>(m, "RenderPipeline")
			.def("getTypeName", &PyRenderPipeline::getTypeName);
	}
}
