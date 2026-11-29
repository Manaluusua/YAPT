#pragma once

#include <Gfx/ShaderPipelineReflectionBase.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>

namespace YAPT
{
	class ShaderPipelineReflectionDx12 : public ShaderPipelineReflectionBase
	{
	public:
		ShaderPipelineReflectionDx12(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);
		virtual ~ShaderPipelineReflectionDx12();

	private:

		void init(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);

	};

}