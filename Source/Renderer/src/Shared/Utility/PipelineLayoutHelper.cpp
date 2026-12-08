#include <Renderer/Shared/Utility/PipelineLayoutHelper.h>
#include <unordered_map>
#include <new>
#include <Gfx/GfxApi.h>
#include <Common/CommonUtilities.h>
#include <algorithm>
#include <Common/Logger.h>
#include <assert.h>
namespace YAPT
{
	uint64_t packToLayoutDefKey(uint32_t descSet, uint32_t bindingPoint)
	{
		uint64_t key = uint64_t(descSet) << 32 | bindingPoint;
		return key;
	}

	PipelineLayoutHelper::PipelineLayoutHelper()
		:m_gfx(YAPT_NULL_HANDLE),
		m_pipelineLayout(YAPT_NULL_HANDLE),
		m_pushConstantSizeInBytes(0)

	{

	}

	DescriptorSetLayoutHandle PipelineLayoutHelper::getDescriptorSetLayoutHandle(size_t index) const
	{
		return index < m_descriptorSetLayouts.size() ? m_descriptorSetLayouts[index] : YAPT_NULL_HANDLE;
	}

	DescriptorSetUtility& PipelineLayoutHelper::getDescriptorSetUtility(size_t index)
	{
		return m_descriptorSetUtilities[index];
	}

	size_t PipelineLayoutHelper::getDescriptorSetCount() const
	{
		return m_descriptorSetLayouts.size();
	}

	uint32_t PipelineLayoutHelper::getPushConstantSizeInBytes() const
	{
		return m_pushConstantSizeInBytes;
	}

	PipelineLayoutHelper::PipelineLayoutHelper(PipelineLayoutHelper&& other) noexcept
		:m_descriptorSetLayoutDefinitions(std::move(other.m_descriptorSetLayoutDefinitions)),
		m_descriptorSetLayouts(std::move(other.m_descriptorSetLayouts)),
		m_descriptorSetUtilities(std::move(other.m_descriptorSetUtilities)),
		m_externalDescSetLayouts(std::move(other.m_externalDescSetLayouts)),
		m_bindingPointMappings(std::move(other.m_bindingPointMappings)),
		m_pipelineLayout(other.m_pipelineLayout),
		m_pushConstantSizeInBytes(other.m_pushConstantSizeInBytes),
		m_gfx(other.m_gfx)
	{
		other.m_pipelineLayout = YAPT_NULL_HANDLE;
	}

	PipelineLayoutHelper& PipelineLayoutHelper::operator=(PipelineLayoutHelper&& other) noexcept
	{
		if (this != &other)
		{
			this->~PipelineLayoutHelper();
			new (this) PipelineLayoutHelper(std::move(other));
		}
		return *this;
	}

	void PipelineLayoutHelper::setBindingPointMapping(uint64_t bindingPoint, size_t layoutDefIndex)
	{
		for (BindingPointMapping& mapping : m_bindingPointMappings)
		{
			if (mapping.bindingPoint == bindingPoint)
			{
				mapping.layoutDefIndex = layoutDefIndex;
				return;
			}
		}
		m_bindingPointMappings.push_back({ bindingPoint, layoutDefIndex });
	}

	const PipelineLayoutHelper::BindingPointMapping* PipelineLayoutHelper::findBindingPointMapping(uint64_t bindingPoint) const
	{
		for (const BindingPointMapping& mapping : m_bindingPointMappings)
		{
			if (mapping.bindingPoint == bindingPoint)
			{
				return &mapping;
			}
		}
		return nullptr;
	}

	PipelineLayoutHelper::~PipelineLayoutHelper()
	{
		if (m_pipelineLayout != YAPT_NULL_HANDLE)
		{
			Gfx::destroyPipelineLayout(m_gfx, m_pipelineLayout);
		}

		//when layout explicitly given from outside, its assumed to be owned by something else
		for (size_t i = 0; i < m_externalDescSetLayouts.size(); ++i)
		{
			size_t externalDescSetIndex = m_externalDescSetLayouts[i];
			m_descriptorSetLayouts[externalDescSetIndex] = YAPT_NULL_HANDLE;
		}

		

		for (size_t i = 0; i < m_descriptorSetLayouts.size(); ++i)
		{
			if (m_descriptorSetLayouts[i] != YAPT_NULL_HANDLE)
			{
				Gfx::destroyDescriptorSetLayout(m_gfx, m_descriptorSetLayouts[i]);
			}
			
		}
	}

	void PipelineLayoutHelper::initFromShaderReflection(GfxApiHandle gfx, ShaderPipelineReflection* refl)
	{
		m_gfx = gfx;
		m_pushConstantSizeInBytes = refl->getPushConstantSizeInBytes();
		m_descriptorSetLayoutDefinitions.resize(refl->getHighestDescSetIndex() + 1);
		for (size_t descSetIndex = 0; descSetIndex < m_descriptorSetLayoutDefinitions.size(); ++descSetIndex)
		{
			DescriptorSetLayoutDef& layoutDef = m_descriptorSetLayoutDefinitions[descSetIndex];
			const ShaderPipelineReflection::ResourceBinding* shdResBindings = refl->getBindingDefinitionsForDescSet(descSetIndex);
			size_t numBindings = refl->getNumberOfBindingDefinitionsForDescSet(descSetIndex);
			layoutDef.bindings.resize(numBindings);
			layoutDef.extraData.resize(numBindings);
			for (size_t bindingDefinitionIndex = 0; bindingDefinitionIndex < numBindings; ++bindingDefinitionIndex)
			{
				const ShaderPipelineReflection::ResourceBinding& shdResBinding = shdResBindings[bindingDefinitionIndex];
				DescriptorSetLayoutBinding& binding = layoutDef.bindings[bindingDefinitionIndex];

				binding.accessFlags = shdResBinding.accessFlags;
				binding.bindingIndex = shdResBinding.bindingIndex;
				binding.descriptorCount = shdResBinding.descriptorCount;
				binding.shaderStages = shdResBinding.shaderStages;
				binding.type = shdResBinding.type;
				binding.staticSamplers = nullptr;

				setBindingPointMapping(packToLayoutDefKey((uint32_t)descSetIndex, binding.bindingIndex), bindingDefinitionIndex);
			}

		}

		m_descriptorSetLayouts.resize(m_descriptorSetLayoutDefinitions.size(), YAPT_NULL_HANDLE);
	}

	void PipelineLayoutHelper::setExplicitDescriptorSetLayout(size_t descSetIndex, const DescriptorSetLayoutBinding* bindings, size_t bindingCount, DescriptorSetLayoutHandle layoutHandle)
	{
		m_descriptorSetLayoutDefinitions[descSetIndex].bindings.assign(bindings, bindings + bindingCount);
		m_descriptorSetLayouts[descSetIndex] = layoutHandle;
		m_externalDescSetLayouts.push_back(descSetIndex);
	}

	void PipelineLayoutHelper::initRaytraceLayoutFromShaderReflections(GfxApiHandle gfx, ShaderPipelineReflection** reflections, size_t numberOfReflectionData)
	{
		m_gfx = gfx;
		 
		size_t highestDescSetIndex = 0;

		for (size_t reflIndex = 0; reflIndex < numberOfReflectionData; ++reflIndex)
		{
			ShaderPipelineReflection* refl = reflections[reflIndex];
			highestDescSetIndex = max(highestDescSetIndex, refl->getHighestDescSetIndex());
			m_pushConstantSizeInBytes = max(m_pushConstantSizeInBytes, refl->getPushConstantSizeInBytes());
		}

		m_descriptorSetLayoutDefinitions.resize(highestDescSetIndex + 1);
		 
		std::unordered_map<size_t, DescriptorSetLayoutBinding> bindings;

		for (size_t descSetIndex = 0; descSetIndex < m_descriptorSetLayoutDefinitions.size(); ++descSetIndex)
		{
			bindings.clear();
			for (size_t reflIndex = 0; reflIndex < numberOfReflectionData; ++reflIndex)
			{
				ShaderPipelineReflection* refl = reflections[reflIndex];
				const ShaderPipelineReflection::ResourceBinding* shdResBindings = refl->getBindingDefinitionsForDescSet(descSetIndex);
				if (shdResBindings == nullptr) continue;
				size_t numBindings = refl->getNumberOfBindingDefinitionsForDescSet(descSetIndex);

				for (size_t bindingDefinitionIndex = 0; bindingDefinitionIndex < numBindings; ++bindingDefinitionIndex)
				{
					const ShaderPipelineReflection::ResourceBinding& shdResBinding = shdResBindings[bindingDefinitionIndex];

					DescriptorSetLayoutBinding* dstBinding;

					auto iter = bindings.find(shdResBinding.bindingIndex);

					if (iter != bindings.end())
					{
						dstBinding = &iter->second;

						//simple sanity check
						assert(dstBinding->accessFlags == shdResBinding.accessFlags);
						assert(dstBinding->bindingIndex == shdResBinding.bindingIndex);
						assert(dstBinding->descriptorCount == shdResBinding.descriptorCount);
						assert(dstBinding->type == shdResBinding.type);
						dstBinding->shaderStages |= shdResBinding.shaderStages;
					}
					else
					{
						dstBinding = &bindings[shdResBinding.bindingIndex];
						dstBinding->accessFlags = shdResBinding.accessFlags;
						dstBinding->bindingIndex = shdResBinding.bindingIndex;
						dstBinding->descriptorCount = shdResBinding.descriptorCount;
						dstBinding->type = shdResBinding.type;
						dstBinding->staticSamplers = nullptr;
						dstBinding->shaderStages = shdResBinding.shaderStages;
					}
				}
			}

			DescriptorSetLayoutDef& layoutDef = m_descriptorSetLayoutDefinitions[descSetIndex];
			layoutDef.bindings.reserve(bindings.size());
			layoutDef.extraData.resize(bindings.size());

			for (auto iter = bindings.begin(); iter != bindings.end(); ++iter)
			{
				layoutDef.bindings.push_back(iter->second);
			}

			std::sort(layoutDef.bindings.begin(), layoutDef.bindings.end(),
				[](const DescriptorSetLayoutBinding& a, const DescriptorSetLayoutBinding& b)
				{
					return a.bindingIndex < b.bindingIndex;
				});
		}
		m_descriptorSetLayouts.resize(m_descriptorSetLayoutDefinitions.size(), YAPT_NULL_HANDLE);

		for (size_t descSetIndex = 0; descSetIndex < m_descriptorSetLayoutDefinitions.size(); ++descSetIndex)
		{
			const DescriptorSetLayoutDef& def = m_descriptorSetLayoutDefinitions[descSetIndex];
			for (size_t bindingDefIndex = 0; bindingDefIndex < def.bindings.size(); ++bindingDefIndex)
			{
				setBindingPointMapping(packToLayoutDefKey((uint32_t)descSetIndex, def.bindings[bindingDefIndex].bindingIndex), bindingDefIndex);
			}

		}
	}
	    
	void PipelineLayoutHelper::setStaticSamplers(const ShaderPipelineReflection::NameMapping& mapping, SamplerHandle* samplers)
	{
		setStaticSamplers(mapping.descSetIndex, mapping.bindingPoint, samplers);
	}

	void PipelineLayoutHelper::setStaticSamplers(uint32_t descSetInd, uint32_t bindingPoint, SamplerHandle* samplers)
	{
		assert(descSetInd < m_descriptorSetLayoutDefinitions.size());
		assert(bindingPoint <= m_descriptorSetLayoutDefinitions[descSetInd].bindings.back().bindingIndex);

		const BindingPointMapping* mapping = findBindingPointMapping(packToLayoutDefKey(descSetInd, bindingPoint));

		if (mapping == nullptr)
		{
			YAPT_LOG_FATAL_ERROR("Can't set static sampler to descset %d, binding point %d, can't find definition for it", descSetInd, bindingPoint);
			return;
		}

		size_t defIndex = mapping->layoutDefIndex;

		DescriptorSetLayoutBinding& binding = m_descriptorSetLayoutDefinitions[descSetInd].bindings[defIndex];
		ExtraData& extra = m_descriptorSetLayoutDefinitions[descSetInd].extraData[defIndex];
		
		extra.samplerHandles.assign(samplers, samplers + binding.descriptorCount);

		m_descriptorSetLayoutDefinitions[descSetInd].bindings[defIndex].staticSamplers = extra.samplerHandles.data();
		
	}

	bool PipelineLayoutHelper::setStaticSamplers(const char* name, const ShaderPipelineReflection& refl, ShaderModuleType module, SamplerHandle* samplers)
	{
		ShaderPipelineReflection::NameMapping mapping;
		bool found = refl.getNameMapping(module, name, mapping);
		if (found)
		{
			setStaticSamplers(mapping, samplers);
		}
		return found;
	}

	void PipelineLayoutHelper::setDynamic(size_t descSetIndex, size_t bindingPointIndex)
	{
		if (descSetIndex >= m_descriptorSetLayoutDefinitions.size()) return;

		for (size_t i = 0; i < m_descriptorSetLayoutDefinitions[descSetIndex].bindings.size(); ++i)
		{
			DescriptorSetLayoutBinding& binding = m_descriptorSetLayoutDefinitions[descSetIndex].bindings[i];
			if (binding.bindingIndex != bindingPointIndex) continue;

			if (binding.type == DescriptorType::UNIFORM_BUFFER)
			{
				binding.type = DescriptorType::UNIFORM_BUFFER_DYNAMIC;
			}
			else if (binding.type == DescriptorType::STORAGE_BUFFER)
			{
				binding.type = DescriptorType::STORAGE_BUFFER_DYNAMIC;
			}
		}

	}


	void PipelineLayoutHelper::compile()
	{
		assert(m_gfx != YAPT_NULL_HANDLE);
		m_descriptorSetUtilities.resize(m_descriptorSetLayoutDefinitions.size());
		for (size_t i = 0; i < m_descriptorSetLayouts.size(); ++i)
		{
			if (m_descriptorSetLayouts[i] == YAPT_NULL_HANDLE)
			{
				m_descriptorSetLayouts[i] = Gfx::createDescriptorSetLayout(m_gfx, m_descriptorSetLayoutDefinitions[i].bindings.data(), m_descriptorSetLayoutDefinitions[i].bindings.size(), DESCRIPTORSETLAYOUTFLAG_NONE);
			}
			
			m_descriptorSetUtilities[i].init(m_gfx, m_descriptorSetLayouts[i]);
		}
		PipelineLayoutDescription layoutDesc = {};
		layoutDesc.descSetLayouts = m_descriptorSetLayouts.data();
		layoutDesc.numberOfDescSetLayouts = m_descriptorSetLayouts.size();
		layoutDesc.pushConstantSizeInBytes = m_pushConstantSizeInBytes;
		m_pipelineLayout = Gfx::createPipelineLayout(m_gfx, layoutDesc);
		 
	}

	DescriptorSetHandle PipelineLayoutHelper::allocateDescriptorSet(size_t index)
	{
		assert(index < m_descriptorSetUtilities.size());
		return m_descriptorSetUtilities[index].getNewDescriptorSet();
	}
	void PipelineLayoutHelper::deallocateDescriptorSet(size_t index, DescriptorSetHandle handle)
	{
		m_descriptorSetUtilities[index].freeDescriptorSet(handle);
	}

}