#pragma once

#include <Gfx/ShaderPipelineReflectionBase.h>

namespace YAPT
{
	class ShaderPipelineReflectionVk : public ShaderPipelineReflectionBase
	{
	public:
		ShaderPipelineReflectionVk(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);
		virtual ~ShaderPipelineReflectionVk();

	private:

		void init(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);
		
	};

}
