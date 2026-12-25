#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <new>
#include <Renderer/Shared/CRenderer.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
namespace YAPT
{
	PostProcessGraphicsPassUtility::PostProcessGraphicsPassUtility()
		:m_renderer(nullptr),
		m_pso(YAPT_NULL_HANDLE),
		m_renderPassSignature(0),
		m_psoRenderPassSignature(0),
		m_viewportWidth(0),
		m_viewportHeight(0),
		m_externallyOwnedDescSets(0)

	{

	}
	PostProcessGraphicsPassUtility::~PostProcessGraphicsPassUtility()
	{
		deinit();
	}
	void PostProcessGraphicsPassUtility::init(CRenderer* r, const ShaderLibrary::ShaderPipelineInfo* pipelineInfo, const StaticSamplerEntry* staticSamplers, size_t numberOfStaticSamplers, const ExplicitDescriptorSetDefinition* explicitDescSetDefs , size_t numberOfExplicitDescSetDefs)
	{
		m_renderer = r;
		m_layout.initFromShaderReflection(m_renderer->getGfxHandle(), pipelineInfo->reflection);

		for (size_t i = 0; i < numberOfStaticSamplers; ++i)
		{
			const StaticSamplerEntry& s = staticSamplers[i];
			ShaderPipelineReflection::NameMapping nameMapping;
			bool found = pipelineInfo->reflection->getNameMapping(ShaderModuleType::FRAGMENT_MODULE, s.name, nameMapping);
			if (!found)
			{
				YAPT_LOG_ERROR("Unable to bind static sampler, not sampler named %s found from fragment module", s.name);
				continue;
			}
			SamplerHandle sampler = s.sampler;
			m_layout.setStaticSamplers(nameMapping, &sampler);
		}

		for (size_t i = 0; i < numberOfExplicitDescSetDefs; ++i)
		{
			m_layout.setExplicitDescriptorSetLayout(explicitDescSetDefs[i].descSetIndex, explicitDescSetDefs[i].bindings, explicitDescSetDefs[i].bindingCount, explicitDescSetDefs[i].layoutHandle);
		}

		m_layout.compile();

		m_psoDesc.setupShaderStages(pipelineInfo)
			.setVertexBufferDefinitions(m_renderer->getCoreResources()->getDefaultVertexBufferDefinition(DefaultBufferType::FULLSCREEN_PRIMITIVE_POS_UV), 1);
		m_psoDesc.pipelineDesc.renderPass = nullptr;
		m_psoDesc.pipelineDesc.pipelineLayout = m_layout.getPipelineLayoutHandle();

		m_descSetHandles.resize(m_layout.getDescriptorSetCount());
		for (size_t i = 0; i < m_layout.getDescriptorSetCount(); ++i)
		{
			m_descSetHandles[i] = YAPT_NULL_HANDLE;
		}
	}

	void PostProcessGraphicsPassUtility::setRenderPass(RenderNode* node)
	{
		m_psoDesc.pipelineDesc.renderPass = node->getRenderPassHandle();
		m_renderPassSignature = node->getAttachmentSignature();
	}

	void PostProcessGraphicsPassUtility::createPso()
	{
		assert(m_psoDesc.pipelineDesc.renderPass != nullptr);

		if (m_pso != YAPT_NULL_HANDLE)
		{
			Gfx::destroyGraphicsPipelineState(m_renderer->getGfxHandle(), m_pso);
		}
		m_pso = Gfx::createGraphicsPipelineState(m_renderer->getGfxHandle(), m_psoDesc.pipelineDesc);
		m_psoRenderPassSignature = m_renderPassSignature;
	}

	void PostProcessGraphicsPassUtility::createPsoIfRenderPassChanged()
	{
		if (m_pso == YAPT_NULL_HANDLE || m_psoRenderPassSignature != m_renderPassSignature)
		{
			createPso();
		}
	}

	void PostProcessGraphicsPassUtility::deinit()
	{
		if (m_pso != YAPT_NULL_HANDLE)
		{
			Gfx::destroyGraphicsPipelineState(m_renderer->getGfxHandle(), m_pso);
			m_pso = YAPT_NULL_HANDLE;
		}
	}

	void PostProcessGraphicsPassUtility::reserveNewDescriptorSet(size_t index)
	{
		freeDescSet(index);
		DescriptorSetHandle newDescSet = m_layout.getDescriptorSetUtility(index).getNewDescriptorSet();
		m_descSetHandles[index] = newDescSet;
	}

	void PostProcessGraphicsPassUtility::reserveAndUpdateDescriptorSet(size_t index, const DescriptorSetUpdate* updates, size_t updateCount)
	{
		
		reserveNewDescriptorSet(index);
		Gfx::updateDescriptorSet(m_renderer->getGfxHandle(), m_descSetHandles[index], updates, updateCount);
	}

	void PostProcessGraphicsPassUtility::setExternallyOwnedDescriptorSet(size_t index, DescriptorSetHandle handle)
	{
		m_descSetHandles[index] = handle;
		m_externallyOwnedDescSets |= 1ull << index;
	}

	void PostProcessGraphicsPassUtility::setViewportSize(uint32_t width, uint32_t height)
	{
		m_viewportWidth = width;
		m_viewportHeight = height;
	}

	void PostProcessGraphicsPassUtility::drawFullscreenPass(CommandBufferHandle commandBuffer, const void* pushConstants, uint32_t pushConstantsSizeInBytes)
	{
		GfxApiHandle gfx = m_renderer->getGfxHandle();
		Gfx::setGraphicsPipelineState(gfx, commandBuffer, m_pso);
		setViewportAndScissor(gfx, commandBuffer, m_viewportWidth, m_viewportHeight);
		if (pushConstants != nullptr)
		{
			Gfx::pushConstants(gfx, commandBuffer, BindingPoint::BINDING_POINT_GRAPHICS, m_layout.getPipelineLayoutHandle(), 0, pushConstantsSizeInBytes, pushConstants);
		}

		
		Gfx::bindDescriptorSets(gfx, commandBuffer, BindingPoint::BINDING_POINT_GRAPHICS, m_layout.getPipelineLayoutHandle(), m_descSetHandles.data(), 0, m_descSetHandles.size(), nullptr, 0);

		BufferViewHandle vertexBuffers[] = { m_renderer->getCoreResources()->getDefaultBufferView(DefaultBufferType::FULLSCREEN_PRIMITIVE_POS_UV) };

		Gfx::setVertexBuffers(gfx, commandBuffer, vertexBuffers, 1, 0);
		Gfx::setIndexBuffer(gfx, commandBuffer, m_renderer->getCoreResources()->getDefaultBufferView(DefaultBufferType::FULLSCREEN_PRIMITIVE_INDICES));

		Gfx::drawIndexed(gfx, commandBuffer, 3, 1, 0, 0, 0);
	}

	void PostProcessGraphicsPassUtility::pushConstants(CommandBufferHandle commandBuffer, const void* data, uint32_t sizeInBytes, uint32_t offsetInBytes)
	{
		Gfx::pushConstants(m_renderer->getGfxHandle(), commandBuffer, BindingPoint::BINDING_POINT_GRAPHICS, m_layout.getPipelineLayoutHandle(), offsetInBytes, sizeInBytes, data);
	}

	void PostProcessGraphicsPassUtility::freeDescSet(size_t index)
	{
		if (m_descSetHandles[index] == YAPT_NULL_HANDLE) return;

		uint64_t descSetMask = (1ull << index);
		if ((m_externallyOwnedDescSets & descSetMask) == 0)
		{
			m_layout.getDescriptorSetUtility(index).freeDescriptorSet(m_descSetHandles[index]);
		}
		else
		{
			m_externallyOwnedDescSets &= ~descSetMask;
		}

	}



	PostProcessComputePassUtility::PostProcessComputePassUtility()
		:m_renderer(nullptr),
		m_pso(YAPT_NULL_HANDLE),
		m_externallyOwnedDescSets(0)
	{

	}
	PostProcessComputePassUtility::~PostProcessComputePassUtility()
	{
		deinit();
	}

	PostProcessComputePassUtility::PostProcessComputePassUtility(PostProcessComputePassUtility&& other) noexcept
		:m_renderer(other.m_renderer),
		m_layout(std::move(other.m_layout)),
		m_pso(other.m_pso),
		m_stateDesc(other.m_stateDesc),
		m_descSetHandles(std::move(other.m_descSetHandles)),
		m_externallyOwnedDescSets(other.m_externallyOwnedDescSets)
	{
		other.m_pso = YAPT_NULL_HANDLE;
	}

	PostProcessComputePassUtility& PostProcessComputePassUtility::operator=(PostProcessComputePassUtility&& other) noexcept
	{
		if (this != &other)
		{
			this->~PostProcessComputePassUtility();
			new (this) PostProcessComputePassUtility(std::move(other));
		}
		return *this;
	}


	DescriptorSetHandle PostProcessComputePassUtility::getDescriptorSet(size_t index)
	{
		if (index >= m_descSetHandles.size())
		{
			return YAPT_NULL_HANDLE;
		}
		return m_descSetHandles[index];
	}
	void PostProcessComputePassUtility::init(CRenderer* r, const ShaderLibrary::ShaderPipelineInfo* pipelineInfo, const StaticSamplerEntry* staticSamplers, size_t numberOfStaticSamplers, const ExplicitDescriptorSetDefinition* explicitDescSetDefs, size_t numberOfExplicitDescSetDefs)
	{
		m_renderer = r;
		m_layout.initFromShaderReflection(m_renderer->getGfxHandle(), pipelineInfo->reflection);

		for (size_t i = 0; i < numberOfStaticSamplers; ++i)
		{
			const StaticSamplerEntry& s = staticSamplers[i];
			ShaderPipelineReflection::NameMapping nameMapping;
			bool found = pipelineInfo->reflection->getNameMapping(ShaderModuleType::COMPUTE_MODULE, s.name, nameMapping);
			if (!found)
			{
				YAPT_LOG_ERROR("Unable to bind static sampler, not sampler named %s found from fragment module", s.name);
				continue;
			}
			SamplerHandle sampler = s.sampler;
			m_layout.setStaticSamplers(nameMapping, &sampler);
		}

		for (size_t i = 0; i < numberOfExplicitDescSetDefs; ++i)
		{
			m_layout.setExplicitDescriptorSetLayout(explicitDescSetDefs[i].descSetIndex, explicitDescSetDefs[i].bindings, explicitDescSetDefs[i].bindingCount, explicitDescSetDefs[i].layoutHandle);
		}

		m_layout.compile();

		m_descSetHandles.resize(m_layout.getDescriptorSetCount());
		for (size_t i = 0; i < m_layout.getDescriptorSetCount(); ++i)
		{
			m_descSetHandles[i] = YAPT_NULL_HANDLE;
		}
		m_stateDesc.pipelineLayout = m_layout.getPipelineLayoutHandle();
		fillShaderModuleCreateInfo(pipelineInfo->shaderModules[0], m_stateDesc.shaderStage);
	}


	void PostProcessComputePassUtility::createPipelineState()
	{
		if (m_pso != YAPT_NULL_HANDLE)
		{
			Gfx::destroyComputePipelineState(m_renderer->getGfxHandle(), m_pso);
		}

		m_pso = Gfx::createComputePipelineState(m_renderer->getGfxHandle(), m_stateDesc);
	}
	void PostProcessComputePassUtility::deinit()
	{
		if (m_pso != YAPT_NULL_HANDLE)
		{
			Gfx::destroyComputePipelineState(m_renderer->getGfxHandle(), m_pso);
			m_pso = YAPT_NULL_HANDLE;
		}
	}

	void PostProcessComputePassUtility::reserveNewDescriptorSet(size_t index)
	{
		freeDescSet(index);
		DescriptorSetHandle newDescSet = m_layout.getDescriptorSetUtility(index).getNewDescriptorSet();
		m_descSetHandles[index] = newDescSet;
	}

	void PostProcessComputePassUtility::reserveAndUpdateDescriptorSet(size_t index, const DescriptorSetUpdate* updates, size_t updateCount)
	{
		reserveNewDescriptorSet(index);
		Gfx::updateDescriptorSet(m_renderer->getGfxHandle(), m_descSetHandles[index], updates, updateCount);
	}

	void PostProcessComputePassUtility::setExternallyOwnedDescriptorSet(size_t index, DescriptorSetHandle handle)
	{
		m_descSetHandles[index] = handle;
		m_externallyOwnedDescSets |= 1ull << index;
	}

	void PostProcessComputePassUtility::dispatch(CommandBufferHandle commandBuffer, uint32_t x, uint32_t y, uint32_t z)
	{
		bindForDispatch(commandBuffer);
		Gfx::dispatch(m_renderer->getGfxHandle(), commandBuffer, x,y,z);
	}

	void PostProcessComputePassUtility::dispatchIndirect(CommandBufferHandle commandBuffer, BufferHandle argumentBuffer, size_t argumentOffsetInBytes)
	{
		bindForDispatch(commandBuffer);
		Gfx::dispatchIndirect(m_renderer->getGfxHandle(), commandBuffer, argumentBuffer, argumentOffsetInBytes);
	}

	void PostProcessComputePassUtility::bindForDispatch(CommandBufferHandle commandBuffer)
	{
		GfxApiHandle gfx = m_renderer->getGfxHandle();
		Gfx::setComputePipelineState(gfx, commandBuffer, m_pso);
		Gfx::bindDescriptorSets(gfx, commandBuffer, BindingPoint::BINDING_POINT_COMPUTE, m_layout.getPipelineLayoutHandle(), m_descSetHandles.data(), 0, m_descSetHandles.size(), nullptr, 0);
	}

	void PostProcessComputePassUtility::pushConstants(CommandBufferHandle commandBuffer, const void* data, uint32_t sizeInBytes, uint32_t offsetInBytes)
	{
		Gfx::pushConstants(m_renderer->getGfxHandle(), commandBuffer, BindingPoint::BINDING_POINT_COMPUTE, m_layout.getPipelineLayoutHandle(), offsetInBytes, sizeInBytes, data);
	}

	void PostProcessComputePassUtility::freeDescSet(size_t index)
	{
		if (m_descSetHandles[index] == YAPT_NULL_HANDLE) return;

		uint64_t descSetMask = (1ull << index);
		if ((m_externallyOwnedDescSets & descSetMask) == 0)
		{
			m_layout.getDescriptorSetUtility(index).freeDescriptorSet(m_descSetHandles[index]);
		}
		else
		{
			m_externallyOwnedDescSets &= ~descSetMask;
		}

	}
}