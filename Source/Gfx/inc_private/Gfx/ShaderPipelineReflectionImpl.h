#pragma once

#include <Gfx/ShaderPipelineReflection.h>
#include <Common/Vector.h>
#include <string>
#include <unordered_map>

namespace YAPT
{
	class ShaderPipelineReflectionImpl : public ShaderPipelineReflection
	{
	public:

		ShaderPipelineReflectionImpl();
		virtual ~ShaderPipelineReflectionImpl();

		size_t getHighestDescSetIndex() const override;

		size_t getNumberOfBindingDefinitionsForDescSet(size_t index) const override;

		const ResourceBinding* getBindingDefinitionsForDescSet(size_t index) const override;

		bool getNameMapping(ShaderModuleType type, const char* resourceName, NameMapping& mapping) const override;

		bool hasShaderTableBuffer() const override { return m_hasShaderTableBuffer; }

		size_t getNumberOfInputAttributes() const override { return m_inputAttributes.size(); }

		const AttributeSemantic* getInputAttributes() const override { return m_inputAttributes.data(); }

		uint32_t getPushConstantSizeInBytes() const override { return m_pushConstantSizeInBytes; }


	protected:

		struct DescriptorSetReflection
		{
			Vector<ResourceBinding> bindingDefinitions;
		};

		struct ShaderTableBufferEntry
		{
			uint32_t descSetIndex;
			uint32_t bindingPoint;
		};

		Vector<DescriptorSetReflection> m_reflectionDataPerDescSet;
		std::unordered_map<std::string, NameMapping> m_nameMappings[(size_t)ShaderModuleType::LAST];
		Vector<AttributeSemantic> m_inputAttributes;
		bool m_hasShaderTableBuffer;
		uint32_t m_pushConstantSizeInBytes;
	};

}
