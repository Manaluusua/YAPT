#pragma once

#include <Gfx/GfxTypes.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>
#include <Gfx/Dx12/PipelineStateUtilityDx12.h>
#include <Common/Vector.h>
namespace YAPT
{
	class ResourceManagerDx12;
	class GraphicsPipelineStateDx12
	{
	public:
		GraphicsPipelineStateDx12(ResourceManagerDx12& resMngr, const GraphicsPipelineStateDesc& desc);
		~GraphicsPipelineStateDx12();

		void bind(CommandBufferHandleDx12* cmdBuffer);
		size_t getStrideForVertexBuffer(size_t index) const { return m_perVertexBufferStrides[index]; }
	private:
		ResourceManagerDx12& m_resMngr;
		RCPtr<ID3D12RootSignature> m_signature;
		RCPtr<ID3D12PipelineState> m_pipelineState;
		RCPtr<PipelineLayoutDx12> m_layout;
		Vector<size_t> m_perVertexBufferStrides;
		Vector<D3D12_VIEWPORT> m_viewPorts;
		Vector<D3D12_RECT> m_scissors;
		float m_blendFactor[4];
		UINT m_stencilReference;
		DynamicPipelineStates m_dynamicStates;

		D3D12_PRIMITIVE_TOPOLOGY m_topology;
	};


}