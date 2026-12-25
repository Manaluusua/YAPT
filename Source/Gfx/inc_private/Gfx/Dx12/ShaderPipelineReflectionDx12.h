#pragma once

#include <Gfx/ShaderPipelineReflectionImpl.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>

namespace YAPT
{
	class ShaderPipelineReflectionDx12 : public ShaderPipelineReflectionImpl
	{
	public:
		ShaderPipelineReflectionDx12(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);
		virtual ~ShaderPipelineReflectionDx12();

	private:

		void init(ShaderModuleHandle* shaderModules, size_t shaderModuleCount);

	};

}