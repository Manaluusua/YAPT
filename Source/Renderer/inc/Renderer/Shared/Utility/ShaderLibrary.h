#pragma once
#include <vector>
#include <string>

#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Gfx/ShaderPipelineReflection.h>
#include <unordered_map>
namespace YAPT
{
	//registration (source directories, pipeline definitions) only while the render thread is idle
	class ShaderLibrary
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

		ShaderLibrary(GfxApiHandle gfx);
		~ShaderLibrary();

		//root for root relative includes ("common/x.hlsl"), searched in the order they were added after the including file's own folder.
		//relative paths resolve against the working directory
		RENDERER_MODULE_INTERFACE void addShaderSourceDirectory(const char* path);

		//sourceFile entries in the json resolve against sourceRoot first, then the other source directories in order. A relative jsonPath resolves against sourceRoot.
		//sourceRoot is added as a source directory if it isn't one yet.
		//pipelines are compiled right away
		RENDERER_MODULE_INTERFACE bool loadPipelineDefinitions(const char* jsonPath, const char* sourceRoot);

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
			uint32_t shaderModelMinor;
		};

		struct ShaderPipelineInternal
		{
			std::vector<ShaderStageDefinition> stages;
			std::vector<ShaderModuleInfo> moduleStorage;
			ShaderPipelineInfo info;
		};

		static std::string toAbsolutePath(const std::string& path);
		std::string resolveSourceFile(const std::string& sourceFile, const std::string& sourceRoot) const;
		bool parsePipelineDefinitions(const std::string& jsonPath, const std::string& sourceRoot, std::vector<std::string>& loadedNamesOut);
		void compilePipeline(ShaderPipelineInternal& pipeline);

		GfxApiHandle m_gfx;
		std::vector<std::string> m_sourceDirectories;
		std::unordered_map<std::string, ShaderPipelineInternal> m_loadedShaderPipelines;
	};
}
