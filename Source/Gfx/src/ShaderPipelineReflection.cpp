#include <Gfx/ShaderPipelineReflectionBase.h>

namespace YAPT
{
	ShaderPipelineReflectionBase::ShaderPipelineReflectionBase()
	{
		m_hasShaderTableBuffer = false;

	}
	ShaderPipelineReflectionBase::~ShaderPipelineReflectionBase()
	{

	}

	size_t ShaderPipelineReflectionBase::getHighestDescSetIndex() const
	{
		return m_reflectionDataPerDescSet.size() - 1;
	}

	size_t ShaderPipelineReflectionBase::getNumberOfBindingDefinitionsForDescSet(size_t index) const
	{
		if (index > getHighestDescSetIndex()) return 0;
		return m_reflectionDataPerDescSet[index].bindingDefinitions.size();
	}

	const ShaderPipelineReflection::ResourceBinding* ShaderPipelineReflectionBase::getBindingDefinitionsForDescSet(size_t index) const
	{
		if (index > getHighestDescSetIndex()) return nullptr;
		return m_reflectionDataPerDescSet[index].bindingDefinitions.data();
	}

	bool ShaderPipelineReflectionBase::getNameMapping(ShaderModuleType type, const char* resourceName, NameMapping& mapping) const
	{
		size_t ind = (size_t)type;
		auto iter = m_nameMappings[ind].find(resourceName);
		if (iter != m_nameMappings[ind].end())
		{
			mapping = iter->second;
			return true;
		}
		return false;
	}



}