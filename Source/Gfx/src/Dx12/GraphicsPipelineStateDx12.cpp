#include <Gfx/Dx12/GraphicsPipelineStateDx12.h>
#include <Gfx/Dx12/ResourceManagerDx12.h>
#include <Gfx/Dx12/YaptToDx12Conversions.h>

namespace YAPT
{
	GraphicsPipelineStateDx12::GraphicsPipelineStateDx12(ResourceManagerDx12& resMngr, const GraphicsPipelineStateDesc& desc)
		:m_resMngr(resMngr),
		m_layout(native(desc.pipelineLayout))

	{
		//assign without incrementing the counter
		*(&m_signature) = createRootSignature(resMngr.getDevice(), m_layout.get(), D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

		assert(m_signature.get() != nullptr);

		D3D12_GRAPHICS_PIPELINE_STATE_DESC graphicsStateDesc;

		graphicsStateDesc.pRootSignature = m_signature.get();


		fillGraphicsPipelineStateShaderStages(desc.shaderStages, desc.numberOfShaderStages, graphicsStateDesc);
		fillStreamOutputDesc(graphicsStateDesc.StreamOutput);
		fillBlendDesc(*desc.blendStateDescription, desc.multisampleState->enableAlphaToCoverage, graphicsStateDesc.BlendState);
		fillRasterizerDesc(*desc.rasterizerStateDescription, desc.multisampleState->sampleCount != SampleCount::SAMPLE_COUNT_1, graphicsStateDesc.RasterizerState);
		fillDepthStencilDesc(*desc.depthStencilState, graphicsStateDesc.DepthStencilState);

		graphicsStateDesc.NumRenderTargets = native(desc.renderPass)->renderTargetCount;
		for (size_t i = 0; i < 8; ++i)
		{
			if (i < graphicsStateDesc.NumRenderTargets)
			{
				graphicsStateDesc.RTVFormats[i] = native(desc.renderPass)->rtvFormats[i];
			}
			else
			{
				graphicsStateDesc.RTVFormats[i] = DXGI_FORMAT_UNKNOWN;
			}
			
		}
		graphicsStateDesc.DSVFormat = native(desc.renderPass)->dsvFormat;

		graphicsStateDesc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
		graphicsStateDesc.SampleMask = (UINT)desc.multisampleState->sampleMask;
		graphicsStateDesc.SampleDesc.Count = (UINT)std::pow(2.f, (float)desc.multisampleState->sampleCount);
		graphicsStateDesc.SampleDesc.Quality = (UINT)desc.multisampleState->minSampleShading;
		graphicsStateDesc.PrimitiveTopologyType = yaptToDx12PrimitiveTopologyType(desc.primitivetopology);
		graphicsStateDesc.NodeMask = 0;
		graphicsStateDesc.CachedPSO.CachedBlobSizeInBytes = 0;
		graphicsStateDesc.CachedPSO.pCachedBlob = nullptr;
		graphicsStateDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

		//static states, applied when the pso is bound
		m_dynamicStates = desc.dynamicPipelineStates;
		if ((m_dynamicStates & DYNAMIC_PIPELINESTATE_VIEWPORT) == 0)
		{
			assert(desc.viewports != nullptr);
			m_viewPorts.resize(desc.numberOfViewportsAndScissors);
			for (size_t i = 0; i < desc.numberOfViewportsAndScissors; ++i)
			{
				yaptViewportToDx12(desc.viewports[i], m_viewPorts[i]);
			}
		}
		if ((m_dynamicStates & DYNAMIC_PIPELINESTATE_SCISSOR) == 0)
		{
			assert(desc.scissors != nullptr);
			m_scissors.resize(desc.numberOfViewportsAndScissors);
			for (size_t i = 0; i < desc.numberOfViewportsAndScissors; ++i)
			{
				yaptScissorToDx12(desc.scissors[i], m_scissors[i]);
			}
		}
		for (size_t i = 0; i < 4; ++i)
		{
			m_blendFactor[i] = desc.blendStateDescription->blendConstants[i];
		}
		m_stencilReference = desc.depthStencilState->stencilFront.reference;

		//input layout
		size_t totalNumberOfVertexAttributes = 0;
		size_t currentVertexAttributeElementDescIndex = 0;
		
		m_perVertexBufferStrides.resize(desc.numberOfVertexBufferLayouts);
		for (size_t i = 0; i < desc.numberOfVertexBufferLayouts; ++i)
		{
			totalNumberOfVertexAttributes += desc.vertexBufferLayouts[i].numberOfVertexAttributes;
			m_perVertexBufferStrides[i] = desc.vertexBufferLayouts[i].stride;
		}
		std::vector<D3D12_INPUT_ELEMENT_DESC> inputElementDescs;
		inputElementDescs.resize(totalNumberOfVertexAttributes);

		for (size_t vertexBufferIndex = 0; vertexBufferIndex < desc.numberOfVertexBufferLayouts; ++vertexBufferIndex)
		{
			const VertexBufferDefinition& vertexBufferDef = desc.vertexBufferLayouts[vertexBufferIndex];
			for (size_t i = 0; i < vertexBufferDef.numberOfVertexAttributes; ++i)
			{
				const VertexInputAttribute& attrib = vertexBufferDef.attributes[i];
				D3D12_INPUT_ELEMENT_DESC& elementDesc = inputElementDescs[currentVertexAttributeElementDescIndex];

				const char* semanticName = getStringFromAttributeSemanticName(attrib.shaderInputSlot.getType());
				assert(semanticName != nullptr);

				elementDesc.InputSlot = (UINT)vertexBufferIndex;
				elementDesc.SemanticName = semanticName;
				elementDesc.SemanticIndex = attrib.shaderInputSlot.getIndex();
				elementDesc.InstanceDataStepRate = vertexBufferDef.vertexInputRate;
				elementDesc.Format = yaptToDx12Format(attrib.format);
				elementDesc.AlignedByteOffset = attrib.perVertexOffset;
				elementDesc.InputSlotClass = vertexBufferDef.vertexInputRate == 0 ? D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA : D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;

				++currentVertexAttributeElementDescIndex;

			}
		}
		graphicsStateDesc.InputLayout.NumElements = (UINT)inputElementDescs.size();
		graphicsStateDesc.InputLayout.pInputElementDescs = inputElementDescs.data();


		ID3D12PipelineState* state;
		checkForDxError(resMngr.getDevice().CreateGraphicsPipelineState(&graphicsStateDesc, IID_PPV_ARGS(&state)));
		*(&m_pipelineState) = state;

		m_topology = yaptToDx12PrimitiveTopology(desc.primitivetopology, desc.tesselationPatchControlPointCount);
	}
	GraphicsPipelineStateDx12::~GraphicsPipelineStateDx12()
	{

	}

	void GraphicsPipelineStateDx12::bind(CommandBufferHandleDx12* cmdBuffer)
	{
		cmdBuffer->cmdList->SetPipelineState(m_pipelineState.get());
		cmdBuffer->cmdList->SetGraphicsRootSignature(m_signature.get());
		cmdBuffer->cmdList->IASetPrimitiveTopology(m_topology);
		if ((m_dynamicStates & DYNAMIC_PIPELINESTATE_SCISSOR) == 0)
		{
			cmdBuffer->cmdList->RSSetScissorRects((UINT)m_scissors.size(), m_scissors.data());
		}
		if ((m_dynamicStates & DYNAMIC_PIPELINESTATE_VIEWPORT) == 0)
		{
			cmdBuffer->cmdList->RSSetViewports((UINT)m_viewPorts.size(), m_viewPorts.data());
		}
		if ((m_dynamicStates & DYNAMIC_PIPELINESTATE_BLEND_CONSTANTS) == 0)
		{
			cmdBuffer->cmdList->OMSetBlendFactor(m_blendFactor);
		}
		if ((m_dynamicStates & DYNAMIC_PIPELINESTATE_STENCIL_REFERENCE) == 0)
		{
			cmdBuffer->cmdList->OMSetStencilRef(m_stencilReference);
		}
		cmdBuffer->boundLayout = m_layout.get();

		cmdBuffer->boundPSO = this;
		cmdBuffer->boundPsoType = CommandBufferHandleDx12::Graphics;
	}
}