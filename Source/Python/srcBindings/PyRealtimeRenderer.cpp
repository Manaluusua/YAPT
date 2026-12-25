#include <PyBindingsCommon.h>
#include <PyRenderer.h>
#include <RealtimeRenderer/RealtimeRendererModule.h>

namespace YAPT
{
	class PyRealtimeRendererModule
	{
	public:
		DECLARE_BINDING_CLASS(PyRealtimeRendererModule);
	};

	DEFINE_BINDING_CLASS(PyRealtimeRendererModule)

	BINDING_FUNC(PyRealtimeRendererModule, m)
	{
		m.def("loadRealtimeModule", [](PyRenderer& renderer) { return loadRealtimeModule(renderer.getRenderer()); });
	}
}
