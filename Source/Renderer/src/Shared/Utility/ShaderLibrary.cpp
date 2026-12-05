#include <Renderer/Shared/Utility/ShaderLibrary.h>
#include <Gfx/GfxApi.h>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <fstream>
#include <filesystem>
#include <Common/CommonUtilities.h>
#include <Common/Logger.h>
#include <stdio.h>

namespace YAPT
{
	using namespace nlohmann;

	bool stringToShaderModuleType(const std::string& str, ShaderModuleType& shdModuleOut)
	{
		const static std::unordered_map<std::string, ShaderModuleType> stringToShaderModuleType
		{
			{"vertex", ShaderModuleType::VERTEX_MODULE},
			{"hull", ShaderModuleType::HULL_MODULE},
			{"domain", ShaderModuleType::DOMAIN_MODULE},
			{"geometry", ShaderModuleType::GEOMETRY_MODULE},
			{"fragment", ShaderModuleType::FRAGMENT_MODULE},
			{"compute",ShaderModuleType::COMPUTE_MODULE},
			{"library",ShaderModuleType::LIBRARY_MODULE},


		};

		auto iter = stringToShaderModuleType.find(str);
		if (iter == stringToShaderModuleType.end())
		{
			return false;
		}

		shdModuleOut = iter->second;

		return true;
	}


	ShaderLibrary::ShaderLibrary(GfxApiHandle gfx)
		:m_gfx(gfx)
	{
	}

	ShaderLibrary::~ShaderLibrary()
	{
		for (auto pipelineIter = m_loadedShaderPipelines.begin(); pipelineIter != m_loadedShaderPipelines.end(); ++pipelineIter)
		{
			ShaderLibrary::ShaderPipelineInfo& shaderPipelineInfo = pipelineIter->second.info;

			if (shaderPipelineInfo.reflection != nullptr)
			{
				Gfx::destroyShaderPipelineReflection(m_gfx, shaderPipelineInfo.reflection);
			}

			for (size_t stageIndex = 0; stageIndex < shaderPipelineInfo.shaderModuleCount; ++stageIndex)
			{
				Gfx::destroyShaderModule(m_gfx, shaderPipelineInfo.shaderModules[stageIndex].handle);
			}
		}
	}

	std::string ShaderLibrary::toAbsolutePath(const std::string& path)
	{
		return std::filesystem::absolute(std::filesystem::path(path)).lexically_normal().string();
	}

	std::string ShaderLibrary::resolveSourceFile(const std::string& sourceFile, const std::string& sourceRoot) const
	{
		std::filesystem::path inOwnRoot = (std::filesystem::path(sourceRoot) / sourceFile).lexically_normal();
		if (std::filesystem::exists(inOwnRoot))
		{
			return inOwnRoot.string();
		}
		for (const std::string& dir : m_sourceDirectories)
		{
			std::filesystem::path candidate = (std::filesystem::path(dir) / sourceFile).lexically_normal();
			if (std::filesystem::exists(candidate))
			{
				return candidate.string();
			}
		}
		YAPT_LOG_ERROR("Shader source %s not found in %s or the other shader source directories", sourceFile.c_str(), sourceRoot.c_str());
		return inOwnRoot.string();
	}

	void ShaderLibrary::addShaderSourceDirectory(const char* path)
	{
		std::string absolutePath = toAbsolutePath(path);
		for (const std::string& dir : m_sourceDirectories)
		{
			if (dir == absolutePath)
			{
				return;
			}
		}
		if (!std::filesystem::is_directory(absolutePath))
		{
			YAPT_LOG_ERROR("Shader source directory %s does not exist", absolutePath.c_str());
		}
		m_sourceDirectories.push_back(absolutePath);
	}

	const ShaderLibrary::ShaderPipelineInfo* ShaderLibrary::getShaderPipeline(const char* name)
	{

		auto iter = m_loadedShaderPipelines.find(name);
		if (iter == m_loadedShaderPipelines.end())
		{
			return nullptr;
		}

		return &iter->second.info;
	}

	bool ShaderLibrary::loadPipelineDefinitions(const char* jsonPath, const char* sourceRoot)
	{
		addShaderSourceDirectory(sourceRoot);
		std::string root = toAbsolutePath(sourceRoot);

		std::filesystem::path json(jsonPath);
		std::string resolvedJsonPath = json.is_absolute() ? json.string() : (std::filesystem::path(root) / json).lexically_normal().string();

		std::vector<std::string> loadedNames;
		if (!parsePipelineDefinitions(resolvedJsonPath, root, loadedNames))
		{
			return false;
		}

		for (const std::string& name : loadedNames)
		{
			compilePipeline(m_loadedShaderPipelines[name]);
		}
		return true;
	}

	void ShaderLibrary::compilePipeline(ShaderPipelineInternal& shaderPipelineDef)
	{
		std::vector<ShaderModuleDefine> definesTemp;
		std::vector<ShaderModuleHandle> shaderModHandles;
		std::vector<const char*> includeDirectories;
		for (const std::string& dir : m_sourceDirectories)
		{
			includeDirectories.push_back(dir.c_str());
		}

		ShaderCompileOptions options;
		options.includeDirectories = includeDirectories.data();
		options.includeDirectoryCount = includeDirectories.size();

		shaderPipelineDef.moduleStorage.resize(shaderPipelineDef.stages.size());
		shaderPipelineDef.info.shaderModules = shaderPipelineDef.moduleStorage.data();
		shaderPipelineDef.info.shaderModuleCount = shaderPipelineDef.moduleStorage.size();

		for (size_t stageIndex = 0; stageIndex < shaderPipelineDef.stages.size(); ++stageIndex)
		{
			ShaderStageDefinition& stageDef = shaderPipelineDef.stages[stageIndex];

			definesTemp.clear();
			for (size_t i = 0; i < stageDef.definitions.size(); ++i)
			{
				definesTemp.push_back({ stageDef.definitions[i].name.c_str(), stageDef.definitions[i].value.c_str() });
			}

			options.shaderModelMinor = stageDef.shaderModelMinor;
			ShaderModuleHandle shdMod = Gfx::createShaderModuleFromFile(m_gfx, stageDef.filePath.c_str(), stageDef.moduletype, stageDef.entryPoint.c_str(), definesTemp.data(), definesTemp.size(), options);
			assert(shdMod != YAPT_NULL_HANDLE);
			shaderPipelineDef.moduleStorage[stageIndex].handle = shdMod;
			shaderPipelineDef.moduleStorage[stageIndex].moduletype = stageDef.moduletype;
			shaderPipelineDef.moduleStorage[stageIndex].entryPoint = stageDef.entryPoint.c_str();

			shaderModHandles.push_back(shdMod);
		}

		shaderPipelineDef.info.reflection = Gfx::createShaderPipelineReflection(m_gfx, shaderModHandles.data(), shaderModHandles.size());
	}

	bool ShaderLibrary::parsePipelineDefinitions(const std::string& jsonPath, const std::string& sourceRoot, std::vector<std::string>& loadedNamesOut)
	{
		std::ifstream ifs(jsonPath);
		if (!ifs.is_open())
		{
			YAPT_LOG_ERROR("Failed to open shader pipeline definitions %s", jsonPath.c_str());
			return false;
		}

		json shaderPipelineDefinitions = json::parse(ifs);
		const json& shaderPipelineObjects = shaderPipelineDefinitions["shaderPipelines"];

		for (auto pipelineIter = shaderPipelineObjects.begin(); pipelineIter != shaderPipelineObjects.end(); ++pipelineIter)
		{
			const std::string& name = pipelineIter.key();
			ShaderPipelineInternal& pipelineDef = m_loadedShaderPipelines[name];

			assert(pipelineDef.stages.size() == 0);
			if (pipelineDef.stages.size() != 0)
			{
				YAPT_LOG_ERROR("Already loaded shaderpipeline %s, skipping...", name.c_str());
				continue;
			}

			const json& stages = pipelineIter->at("stages");
			pipelineDef.stages.reserve(stages.size());
			for (auto stagesIter = stages.begin(); stagesIter != stages.end(); ++stagesIter)
			{
				const std::string& type = stagesIter->at("type");
				ShaderModuleType moduletype;
				bool success = stringToShaderModuleType(type, moduletype);
				if (!success)
				{
					YAPT_LOG_ERROR("Error in loading shaderpipeline definition %s: Pipeline stage %s not recognized", name.c_str(), type.c_str());
					continue;
				}

				pipelineDef.stages.resize(pipelineDef.stages.size() + 1);
				ShaderStageDefinition& stageDef = pipelineDef.stages.back();
				stageDef.moduletype = moduletype;
				const std::string& sourceFile = stagesIter->at("sourceFile");
				stageDef.filePath = resolveSourceFile(sourceFile, sourceRoot);
				stageDef.entryPoint = stagesIter->contains("entryPoint") ? stagesIter->at("entryPoint") : "main";

				//optional "6_<minor>", 6_5 when left out
				stageDef.shaderModelMinor = 5;
				if (stagesIter->contains("shaderModel"))
				{
					const std::string& shaderModel = stagesIter->at("shaderModel");
					unsigned int minor = 0;
					if (sscanf(shaderModel.c_str(), "6_%u", &minor) == 1)
					{
						stageDef.shaderModelMinor = minor;
					}
					else
					{
						YAPT_LOG_ERROR("Error in loading shaderpipeline definition %s: shaderModel %s is not of the form 6_<minor>", name.c_str(), shaderModel.c_str());
					}
				}


				if (stagesIter->contains("defines"))
				{
					const json& defines = stagesIter->at("defines");
					stageDef.definitions.reserve(defines.size());
					for (auto defineIter = defines.begin(); defineIter != defines.end(); ++defineIter)
					{
						if (defineIter->is_array())
						{
							stageDef.definitions.push_back({ defineIter.value()[0], defineIter.value()[1] });
						}
						else
						{
							stageDef.definitions.push_back({ defineIter.value(), "1" });
						}

					}
				}

			}

			loadedNamesOut.push_back(name);
		}

		return true;
	}
}
