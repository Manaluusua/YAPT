#include <PyBindingsCommon.h>
#include <PyRenderer.h>
#include <PathTracer/PathTracerModule.h>

namespace YAPT
{
	class PyPathTracerModule
	{
	public:
		DECLARE_BINDING_CLASS(PyPathTracerModule);
	};

	DEFINE_BINDING_CLASS(PyPathTracerModule)

	BINDING_FUNC(PyPathTracerModule, m)
	{
		m.def("loadPathTracerModule", [](PyRenderer& renderer) { return loadPathTracerModule(renderer.getRenderer()); });
	}
}
