#include <Gfx/ShaderPipelineReflectionImpl.h>

namespace YAPT
{
	ShaderPipelineReflectionImpl::ShaderPipelineReflectionImpl()
	{
		m_hasShaderTableBuffer = false;
		m_pushConstantSizeInBytes = 0;

	}
	ShaderPipelineReflectionImpl::~ShaderPipelineReflectionImpl()
	{

	}

	size_t ShaderPipelineReflectionImpl::getHighestDescSetIndex() const
	{
		return m_reflectionDataPerDescSet.size() - 1;
	}

	size_t ShaderPipelineReflectionImpl::getNumberOfBindingDefinitionsForDescSet(size_t index) const
	{
		if (index > getHighestDescSetIndex()) return 0;
		return m_reflectionDataPerDescSet[index].bindingDefinitions.size();
	}

	const ShaderPipelineReflection::ResourceBinding* ShaderPipelineReflectionImpl::getBindingDefinitionsForDescSet(size_t index) const
	{
		if (index > getHighestDescSetIndex()) return nullptr;
		return m_reflectionDataPerDescSet[index].bindingDefinitions.data();
	}

	bool ShaderPipelineReflectionImpl::getNameMapping(ShaderModuleType type, const char* resourceName, NameMapping& mapping) const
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