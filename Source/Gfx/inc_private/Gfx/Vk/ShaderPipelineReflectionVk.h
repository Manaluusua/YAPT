#pragma once

#include <Gfx/ShaderPipelineReflectionImpl.h>

namespace YAPT
{
	class ShaderPipelineReflectionVk : public ShaderPipelineReflectionImpl
	{
	public:
		ShaderPipelineReflectionVk(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);
		virtual ~ShaderPipelineReflectionVk();

	private:

		void init(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);
		
	};

}
