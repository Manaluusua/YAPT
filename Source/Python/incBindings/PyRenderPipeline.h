#pragma once
#include <PyBindingsCommon.h>
#include <Renderer/RenderPipeline.h>
#include <Common/RCObjectPtr.h>
#include <string>

namespace YAPT
{
	//holds a reference only, the polymorphic RenderPipeline itself is never handed to pybind (py_yapt has RTTI, Renderer does not)
	class PyRenderPipeline
	{
	public:
		DECLARE_BINDING_CLASS(PyRenderPipeline);
		PyRenderPipeline(const RCObjectPtr<RenderPipeline>& pipeline, const char* typeName);
		~PyRenderPipeline();

		const char* getTypeName() const { return m_typeName.c_str(); }
		RenderPipeline* getPipeline() const { return m_pipeline.get(); }

	private:
		RCObjectPtr<RenderPipeline> m_pipeline;
		std::string m_typeName;
	};
}
