#pragma once

#include <Gfx/GfxTypes.h>

#define SHADERTABLE_EXTRADATA_NAME "___ShaderTableExtraData___"

namespace YAPT
{
	//created and destroyed through Gfx::createShaderPipelineReflection/destroyShaderPipelineReflection
	class ShaderPipelineReflection
	{
	public:

		struct ResourceBinding
		{
			uint32_t bindingIndex = uint32_t(-1);
			uint32_t descriptorCount = 0;
			DescriptorType type = DescriptorType::SAMPLER;
			AccessFlags accessFlags = 0;
			ShaderStages shaderStages = 0;
		};

		struct NameMapping
		{
			uint32_t descSetIndex;
			uint32_t bindingPoint;
		};

		virtual ~ShaderPipelineReflection() {}

		virtual size_t getHighestDescSetIndex() const = 0;

		virtual size_t getNumberOfBindingDefinitionsForDescSet(size_t index) const = 0;

		virtual const ResourceBinding* getBindingDefinitionsForDescSet(size_t index) const = 0;

		virtual bool getNameMapping(ShaderModuleType type, const char* resourceName, NameMapping& mapping) const = 0;

		virtual bool hasShaderTableBuffer() const = 0;

		virtual size_t getNumberOfInputAttributes() const = 0;

		virtual const AttributeSemantic* getInputAttributes() const = 0;

		//the largest push constant block any of the modules declares, 0 if none
		virtual uint32_t getPushConstantSizeInBytes() const = 0;
	};

}
