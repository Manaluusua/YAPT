#pragma once
#include <vector>
#include <string>

#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Gfx/ShaderPipelineReflection.h>
#include <unordered_map>
namespace YAPT
{
	

	class ShaderLoader
	{
	public:
		struct ShaderModuleInfo
		{
			ShaderModuleType moduletype;
			ShaderModuleHandle handle;
			const char* entryPoint;
		};

		struct ShaderPipelineInfo
		{
			const ShaderModuleInfo* shaderModules;
			size_t shaderModuleCount;
			ShaderPipelineReflection* reflection;
		};


		ShaderLoader(GfxApiHandle gfx);
		~ShaderLoader();

		RENDERER_MODULE_INTERFACE const ShaderPipelineInfo* getShaderPipeline(const char* name);

	private:

		struct ShaderStageDefine
		{
			std::string name;
			std::string value;
		};

		struct ShaderStageDefinition
		{
			ShaderModuleType moduletype;
			std::string filePath;
			std::string entryPoint;
			std::vector<ShaderStageDefine> definitions;
		};

		struct ShaderPipelineInternal
		{
			std::vector<ShaderStageDefinition> stages;
			std::vector<ShaderModuleInfo> moduleStorage;
			ShaderPipelineInfo info;
		};

		void loadJson();
		void loadDefaultShaders();


		GfxApiHandle m_gfx;
		std::unordered_map<std::string, ShaderPipelineInternal> m_loadedShaderPipelines;
	};

	

}