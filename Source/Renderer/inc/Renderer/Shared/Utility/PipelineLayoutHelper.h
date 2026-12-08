#pragma once
#include <Gfx/ShaderPipelineReflection.h>
#include <Renderer/CommonDefines.h>
#include <Gfx/GfxTypes.h>
#include <Renderer/Shared/Utility/DescriptorSetUtility.h>
#include <Common/Vector.h>
namespace YAPT
{
	class PipelineLayoutHelper
	{
	public:
		RENDERER_MODULE_INTERFACE PipelineLayoutHelper();
		RENDERER_MODULE_INTERFACE ~PipelineLayoutHelper();
		RENDERER_MODULE_INTERFACE PipelineLayoutHelper(PipelineLayoutHelper&&) noexcept;
		RENDERER_MODULE_INTERFACE PipelineLayoutHelper& operator=(PipelineLayoutHelper&&) noexcept;

		RENDERER_MODULE_INTERFACE void initFromShaderReflection(GfxApiHandle gfx, ShaderPipelineReflection* refl);
		RENDERER_MODULE_INTERFACE void initRaytraceLayoutFromShaderReflections(GfxApiHandle gfx, ShaderPipelineReflection** reflections, size_t numberOfReflectionData); //relevant only for raytracing

		RENDERER_MODULE_INTERFACE void setStaticSamplers(uint32_t descSetInd, uint32_t bindingDefinitionIndex, SamplerHandle* samplers);
		RENDERER_MODULE_INTERFACE void setStaticSamplers(const ShaderPipelineReflection::NameMapping& mapping, SamplerHandle* samplers);
		RENDERER_MODULE_INTERFACE bool setStaticSamplers(const char* name, const ShaderPipelineReflection& refl, ShaderModuleType module, SamplerHandle* samplers);

		RENDERER_MODULE_INTERFACE void setExplicitDescriptorSetLayout(size_t descSetIndex, const DescriptorSetLayoutBinding* bindings, size_t bindingCount, DescriptorSetLayoutHandle layoutHandle);

		RENDERER_MODULE_INTERFACE void setDynamic(size_t descSetIndex, size_t bindingPointIndex);

		RENDERER_MODULE_INTERFACE void compile();

		PipelineLayoutHandle getPipelineLayoutHandle() const { return m_pipelineLayout; }
		RENDERER_MODULE_INTERFACE DescriptorSetLayoutHandle getDescriptorSetLayoutHandle(size_t index) const;

		RENDERER_MODULE_INTERFACE DescriptorSetUtility& getDescriptorSetUtility(size_t index);

		RENDERER_MODULE_INTERFACE DescriptorSetHandle allocateDescriptorSet(size_t index);
		RENDERER_MODULE_INTERFACE void deallocateDescriptorSet(size_t index, DescriptorSetHandle handle);

		RENDERER_MODULE_INTERFACE size_t getDescriptorSetCount() const;

		//from the shader reflection, the size of the layout's push constant block
		RENDERER_MODULE_INTERFACE uint32_t getPushConstantSizeInBytes() const;

	private:

		struct ExtraData
		{
			Vector<SamplerHandle> samplerHandles;
		};

		struct DescriptorSetLayoutDef
		{
			Vector<DescriptorSetLayoutBinding> bindings;
			Vector<ExtraData> extraData;
		};

		struct BindingPointMapping
		{
			uint64_t bindingPoint;
			size_t layoutDefIndex;
		};

		void setBindingPointMapping(uint64_t bindingPoint, size_t layoutDefIndex);
		const BindingPointMapping* findBindingPointMapping(uint64_t bindingPoint) const;

		Vector<DescriptorSetLayoutDef> m_descriptorSetLayoutDefinitions;
		Vector<DescriptorSetLayoutHandle> m_descriptorSetLayouts;
		Vector<DescriptorSetUtility> m_descriptorSetUtilities;
		Vector<size_t> m_externalDescSetLayouts;
		Vector<BindingPointMapping> m_bindingPointMappings;

		PipelineLayoutHandle m_pipelineLayout;
		uint32_t m_pushConstantSizeInBytes;

		GfxApiHandle m_gfx;
	};
}
