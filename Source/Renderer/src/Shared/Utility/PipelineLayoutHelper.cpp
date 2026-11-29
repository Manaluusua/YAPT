#include <Renderer/Shared/Utility/PipelineLayoutHelper.h>
#include <unordered_map>
#include <vector>
#include <Gfx/GfxApi.h>
#include <Common/CommonUtilities.h>
#include <algorithm>
#include <Common/Logger.h>
#include <assert.h>
namespace YAPT
{
	struct PipelineLayoutHelper::Impl
	{
		struct ExtraData
		{
			std::vector<SamplerHandle> samplerHandles;
		};

		struct DescriptorSetLayoutDef
		{
			std::vector<DescriptorSetLayoutBinding> bindings;
			std::vector<ExtraData> extraData;
		};

		std::vector<DescriptorSetLayoutDef> m_descriptorSetLayoutDefinitions;
		std::vector<DescriptorSetLayoutHandle> m_descriptorSetLayouts;
		std::vector<DescriptorSetUtility> m_descriptorSetUtilities;
		std::vector<size_t> m_externalDescSetLayouts;

		std::unordered_map<uint64_t, size_t> m_bindingPointToDescriptorSetLayoutDefIndex;
	};

	uint64_t packToLayoutDefKey(uint32_t descSet, uint32_t bindingPoint)
	{
		uint64_t key = uint64_t(descSet) << 32 | bindingPoint;
		return key;
	}

	PipelineLayoutHelper::PipelineLayoutHelper()
		:m_impl(new Impl),
		m_gfx(YAPT_NULL_HANDLE),
		m_pipelineLayout(YAPT_NULL_HANDLE)

	{

	}
	PipelineLayoutHelper::PipelineLayoutHelper(PipelineLayoutHelper&&) noexcept = default;
	PipelineLayoutHelper& PipelineLayoutHelper::operator=(PipelineLayoutHelper&&) noexcept = default;

	DescriptorSetLayoutHandle PipelineLayoutHelper::getDescriptorSetLayoutHandle(size_t index) const
	{
		return index < m_impl->m_descriptorSetLayouts.size() ? m_impl->m_descriptorSetLayouts[index] : YAPT_NULL_HANDLE;
	}

	DescriptorSetUtility& PipelineLayoutHelper::getDescriptorSetUtility(size_t index)
	{
		return m_impl->m_descriptorSetUtilities[index];
	}

	size_t PipelineLayoutHelper::getDescriptorSetCount() const
	{
		return m_impl->m_descriptorSetLayouts.size();
	}

	PipelineLayoutHelper::~PipelineLayoutHelper()
	{
		if (!m_impl) return;
		if (m_pipelineLayout != YAPT_NULL_HANDLE)
		{
			Gfx::destroyPipelineLayout(m_gfx, m_pipelineLayout);
		}

		//when layout explicitly given from outside, its assumed to be owned by something else
		for (size_t i = 0; i < m_impl->m_externalDescSetLayouts.size(); ++i)
		{
			size_t externalDescSetIndex = m_impl->m_externalDescSetLayouts[i];
			m_impl->m_descriptorSetLayouts[externalDescSetIndex] = YAPT_NULL_HANDLE;
		}

		

		for (size_t i = 0; i < m_impl->m_descriptorSetLayouts.size(); ++i)
		{
			if (m_impl->m_descriptorSetLayouts[i] != YAPT_NULL_HANDLE)
			{
				Gfx::destroyDescriptorSetLayout(m_gfx, m_impl->m_descriptorSetLayouts[i]);
			}
			
		}
	}

	void PipelineLayoutHelper::initFromShaderReflection(GfxApiHandle gfx, ShaderPipelineReflection* refl)
	{
		m_gfx = gfx;
		m_impl->m_descriptorSetLayoutDefinitions.resize(refl->getHighestDescSetIndex() + 1);
		for (size_t descSetIndex = 0; descSetIndex < m_impl->m_descriptorSetLayoutDefinitions.size(); ++descSetIndex)
		{
			Impl::DescriptorSetLayoutDef& layoutDef = m_impl->m_descriptorSetLayoutDefinitions[descSetIndex];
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

				m_impl->m_bindingPointToDescriptorSetLayoutDefIndex[packToLayoutDefKey((uint32_t)descSetIndex, binding.bindingIndex)] = bindingDefinitionIndex;
			}

		}

		m_impl->m_descriptorSetLayouts.resize(m_impl->m_descriptorSetLayoutDefinitions.size(), YAPT_NULL_HANDLE);
	}

	void PipelineLayoutHelper::setExplicitDescriptorSetLayout(size_t descSetIndex, const DescriptorSetLayoutBinding* bindings, size_t bindingCount, DescriptorSetLayoutHandle layoutHandle)
	{
		m_impl->m_descriptorSetLayoutDefinitions[descSetIndex].bindings.assign(bindings, bindings + bindingCount);
		m_impl->m_descriptorSetLayouts[descSetIndex] = layoutHandle;
		m_impl->m_externalDescSetLayouts.push_back(descSetIndex);
	}

	void PipelineLayoutHelper::initRaytraceLayoutFromShaderReflections(GfxApiHandle gfx, ShaderPipelineReflection** reflections, size_t numberOfReflectionData)
	{
		m_gfx = gfx;
		 
		size_t highestDescSetIndex = 0;

		for (size_t reflIndex = 0; reflIndex < numberOfReflectionData; ++reflIndex)
		{
			ShaderPipelineReflection* refl = reflections[reflIndex];
			highestDescSetIndex = max(highestDescSetIndex, refl->getHighestDescSetIndex());
		}

		m_impl->m_descriptorSetLayoutDefinitions.resize(highestDescSetIndex + 1);
		 
		std::unordered_map<size_t, DescriptorSetLayoutBinding> bindings;

		for (size_t descSetIndex = 0; descSetIndex < m_impl->m_descriptorSetLayoutDefinitions.size(); ++descSetIndex)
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

			Impl::DescriptorSetLayoutDef& layoutDef = m_impl->m_descriptorSetLayoutDefinitions[descSetIndex];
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
		m_impl->m_descriptorSetLayouts.resize(m_impl->m_descriptorSetLayoutDefinitions.size(), YAPT_NULL_HANDLE);

		for (size_t descSetIndex = 0; descSetIndex < m_impl->m_descriptorSetLayoutDefinitions.size(); ++descSetIndex)
		{
			const Impl::DescriptorSetLayoutDef& def = m_impl->m_descriptorSetLayoutDefinitions[descSetIndex];
			for (size_t bindingDefIndex = 0; bindingDefIndex < def.bindings.size(); ++bindingDefIndex)
			{
				m_impl->m_bindingPointToDescriptorSetLayoutDefIndex[packToLayoutDefKey((uint32_t)descSetIndex, def.bindings[bindingDefIndex].bindingIndex)] = bindingDefIndex;
			}

		}
	}
	    
	void PipelineLayoutHelper::setStaticSamplers(const ShaderPipelineReflection::NameMapping& mapping, SamplerHandle* samplers)
	{
		setStaticSamplers(mapping.descSetIndex, mapping.bindingPoint, samplers);
	}

	void PipelineLayoutHelper::setStaticSamplers(uint32_t descSetInd, uint32_t bindingPoint, SamplerHandle* samplers)
	{
		assert(descSetInd < m_impl->m_descriptorSetLayoutDefinitions.size());
		assert(bindingPoint <= m_impl->m_descriptorSetLayoutDefinitions[descSetInd].bindings.back().bindingIndex);

		auto iter = m_impl->m_bindingPointToDescriptorSetLayoutDefIndex.find(packToLayoutDefKey(descSetInd, bindingPoint));

		if (iter == m_impl->m_bindingPointToDescriptorSetLayoutDefIndex.end())
		{
			YAPT_LOG_FATAL_ERROR("Can't set static sampler to descset %d, binding point %d, can't find definition for it", descSetInd, bindingPoint);
			return;
		}

		size_t defIndex = iter->second;

		DescriptorSetLayoutBinding& binding = m_impl->m_descriptorSetLayoutDefinitions[descSetInd].bindings[defIndex];
		Impl::ExtraData& extra = m_impl->m_descriptorSetLayoutDefinitions[descSetInd].extraData[defIndex];
		
		extra.samplerHandles.assign(samplers, samplers + binding.descriptorCount);

		m_impl->m_descriptorSetLayoutDefinitions[descSetInd].bindings[defIndex].staticSamplers = extra.samplerHandles.data();
		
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
		if (descSetIndex >= m_impl->m_descriptorSetLayoutDefinitions.size()) return;

		for (size_t i = 0; i < m_impl->m_descriptorSetLayoutDefinitions[descSetIndex].bindings.size(); ++i)
		{
			DescriptorSetLayoutBinding& binding = m_impl->m_descriptorSetLayoutDefinitions[descSetIndex].bindings[i];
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
		m_impl->m_descriptorSetUtilities.resize(m_impl->m_descriptorSetLayoutDefinitions.size());
		for (size_t i = 0; i < m_impl->m_descriptorSetLayouts.size(); ++i)
		{
			if (m_impl->m_descriptorSetLayouts[i] == YAPT_NULL_HANDLE)
			{
				m_impl->m_descriptorSetLayouts[i] = Gfx::createDescriptorSetLayout(m_gfx, m_impl->m_descriptorSetLayoutDefinitions[i].bindings.data(), m_impl->m_descriptorSetLayoutDefinitions[i].bindings.size(), DESCRIPTORSETLAYOUTFLAG_NONE);
			}
			
			m_impl->m_descriptorSetUtilities[i].init(m_gfx, m_impl->m_descriptorSetLayouts[i]);
		}
		m_pipelineLayout = Gfx::createPipelineLayout(m_gfx, m_impl->m_descriptorSetLayouts.data(), m_impl->m_descriptorSetLayouts.size());
		 
	}

	DescriptorSetHandle PipelineLayoutHelper::allocateDescriptorSet(size_t index)
	{
		assert(index < m_impl->m_descriptorSetUtilities.size());
		return m_impl->m_descriptorSetUtilities[index].getNewDescriptorSet();
	}
	void PipelineLayoutHelper::deallocateDescriptorSet(size_t index, DescriptorSetHandle handle)
	{
		m_impl->m_descriptorSetUtilities[index].freeDescriptorSet(handle);
	}

}