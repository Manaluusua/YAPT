#pragma once

#include <Common/Vector.h>
#include <Renderer/CommonDefines.h>
#include <renderer/Shared/Utility/PipelineLayoutHelper.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Renderer/Shared/Utility/CommonGpuBufferStructs.h>
#include <Renderer/Shared/Utility/PipelineStateDescriptionUtility.h>

namespace YAPT
{
	class CRenderer;
	class RenderNode;
	class ComputeNode;
	struct StaticSamplerEntry
	{
		const char* name;
		SamplerHandle sampler;
	};

	struct ExplicitDescriptorSetDefinition
	{
		size_t descSetIndex;
		const DescriptorSetLayoutBinding* bindings;
		size_t bindingCount;
		DescriptorSetLayoutHandle layoutHandle;
	};

	class PostProcessGraphicsPassUtility
	{
	public:
		RENDERER_MODULE_INTERFACE PostProcessGraphicsPassUtility();
		RENDERER_MODULE_INTERFACE ~PostProcessGraphicsPassUtility();
		YAPT_NOCOPY(PostProcessGraphicsPassUtility);
		RENDERER_MODULE_INTERFACE void init(CRenderer* r, const ShaderLibrary::ShaderPipelineInfo* pipelineInfo, const StaticSamplerEntry* staticSamplers, size_t numberOfStaticSamplers, const ExplicitDescriptorSetDefinition* explicitDescSetDefs = nullptr, size_t numberOfExplicitDescSetDefs = 0 );
		RENDERER_MODULE_INTERFACE void setRenderPass(RenderNode* node);
		RENDERER_MODULE_INTERFACE void createPso();
		RENDERER_MODULE_INTERFACE void createPsoIfRenderPassChanged();
		RENDERER_MODULE_INTERFACE void deinit();

		RENDERER_MODULE_INTERFACE void reserveNewDescriptorSet(size_t index);
		RENDERER_MODULE_INTERFACE void reserveAndUpdateDescriptorSet(size_t index, const DescriptorSetUpdate* updates, size_t updateCount);
		RENDERER_MODULE_INTERFACE void setExternallyOwnedDescriptorSet(size_t index, DescriptorSetHandle handle);

		RENDERER_MODULE_INTERFACE void setViewportSize(uint32_t width, uint32_t height);
		//pushConstants (sizeInBytes bytes at offset 0) are set after binding the pso, when given
		RENDERER_MODULE_INTERFACE void drawFullscreenPass(CommandBufferHandle commandBuffer, const void* pushConstants = nullptr, uint32_t pushConstantsSizeInBytes = 0);
		//after the pso is bound
		RENDERER_MODULE_INTERFACE void pushConstants(CommandBufferHandle commandBuffer, const void* data, uint32_t sizeInBytes, uint32_t offsetInBytes = 0);

		PipelineLayoutHelper& getPipelineLayoutHelper()  { return m_layout; }
		GraphicsPipelineStateHandle getPso() { return m_pso; }
		GraphicsPipelineStateDescHelper& getPipelineStateHelper() { return m_psoDesc; }

	private:

		RENDERER_MODULE_INTERFACE void freeDescSet(size_t index);

		CRenderer* m_renderer;
		PipelineLayoutHelper m_layout;
		GraphicsPipelineStateDescHelper m_psoDesc;
		GraphicsPipelineStateHandle m_pso;
		uint64_t m_renderPassSignature;
		uint64_t m_psoRenderPassSignature;
		uint32_t m_viewportWidth;
		uint32_t m_viewportHeight;
		Vector<DescriptorSetHandle> m_descSetHandles;
		uint64_t m_externallyOwnedDescSets;
	};

	class PostProcessComputePassUtility
	{
	public:
		RENDERER_MODULE_INTERFACE PostProcessComputePassUtility();
		RENDERER_MODULE_INTERFACE ~PostProcessComputePassUtility();
		RENDERER_MODULE_INTERFACE PostProcessComputePassUtility(PostProcessComputePassUtility&&) noexcept;
		RENDERER_MODULE_INTERFACE PostProcessComputePassUtility& operator=(PostProcessComputePassUtility&&) noexcept;
		RENDERER_MODULE_INTERFACE void init(CRenderer* r, const ShaderLibrary::ShaderPipelineInfo* pipelineInfo, const StaticSamplerEntry* staticSamplers = nullptr, size_t numberOfStaticSamplers = 0, const ExplicitDescriptorSetDefinition* explicitDescSetDefs = nullptr, size_t numberOfExplicitDescSetDefs = 0);


		RENDERER_MODULE_INTERFACE void createPipelineState();
		RENDERER_MODULE_INTERFACE void deinit();

		RENDERER_MODULE_INTERFACE void reserveNewDescriptorSet(size_t index);
		RENDERER_MODULE_INTERFACE void reserveAndUpdateDescriptorSet(size_t index, const DescriptorSetUpdate* updates, size_t updateCount);

		RENDERER_MODULE_INTERFACE void setExternallyOwnedDescriptorSet(size_t index, DescriptorSetHandle handle);

		RENDERER_MODULE_INTERFACE void dispatch(CommandBufferHandle commandBuffer, uint32_t x, uint32_t y, uint32_t z);
		RENDERER_MODULE_INTERFACE void dispatchIndirect(CommandBufferHandle commandBuffer, BufferHandle argumentBuffer, size_t argumentOffsetInBytes);
		//sets the pso and descriptor sets, for dispatching through Gfx directly
		RENDERER_MODULE_INTERFACE void bindForDispatch(CommandBufferHandle commandBuffer);
		//after bindForDispatch
		RENDERER_MODULE_INTERFACE void pushConstants(CommandBufferHandle commandBuffer, const void* data, uint32_t sizeInBytes, uint32_t offsetInBytes = 0);
		RENDERER_MODULE_INTERFACE DescriptorSetHandle getDescriptorSet(size_t index);
		PipelineLayoutHelper& getPipelineLayoutHelper() { return m_layout; }
		ComputePipelineStateHandle getPso() { return m_pso; }

	private:

		RENDERER_MODULE_INTERFACE void freeDescSet(size_t index);

		CRenderer* m_renderer;
		PipelineLayoutHelper m_layout;
		ComputePipelineStateHandle m_pso;
		ComputePipelineStateDesc m_stateDesc;
		Vector<DescriptorSetHandle> m_descSetHandles;
		uint64_t m_externallyOwnedDescSets;
	};
}