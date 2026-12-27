#pragma once
#include <Gfx/GfxTypes.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Common/Vector.h>


namespace YAPT
{

	struct ShaderModuleVk
	{
	public:

		struct ResourceBinding
		{
			std::string name;
			uint32_t bindingIndex;
			uint32_t descriptorCount;
			DescriptorType type;
			AccessFlags accessFlags;
		};

		struct InputAttributes
		{
			AttributeSemantic semantic;
			uint32_t location;
		};

		bool compileFromHLSL(VkDevice device, const char* filepath, ShaderModuleType moduleType, const char* entryPoint, const ShaderModuleDefine* defines, size_t defineCount, const ShaderCompileOptions& options);
		bool reflect();

		ShaderModuleType m_moduleType;
		Vector<char> m_spirv;
		Vector<Vector<ResourceBinding>> m_sortedBindings;
		Vector<InputAttributes> m_inputAttributes;
		uint32_t m_pushConstantSizeInBytes = 0;
		VkShaderModule m_vkShaderModule;
	};
}