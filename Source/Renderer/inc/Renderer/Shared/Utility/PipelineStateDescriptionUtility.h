#pragma once

#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Common/CommonUtilities.h>
#include <Common/Vector.h>
#include <Renderer/Shared/Utility/ShaderLibrary.h>

namespace YAPT
{
	
	RENDERER_MODULE_INTERFACE bool areDefinitionsEqual(const VertexBufferDefinition& a, const VertexBufferDefinition& b);

	RENDERER_MODULE_INTERFACE void fillDefaults(BlendStateDescription& desc);
	RENDERER_MODULE_INTERFACE void fillDefaults(DepthStencilStateDescription& desc);
	RENDERER_MODULE_INTERFACE void fillDefaults(RasterizerStateDescription& desc);
	RENDERER_MODULE_INTERFACE void fillDefaults(MultisampleStateDescription& desc);
	RENDERER_MODULE_INTERFACE void fillDefaults(ViewPort* viewPorts, ScissorRect* scissors, size_t count, float width, float height);
	RENDERER_MODULE_INTERFACE void fillDefaults(BlendTargetDescription* descs, size_t count, bool enableBlend);

	RENDERER_MODULE_INTERFACE void fillDefaults(SamplerDescription& desc, Filter min = Filter::NEAREST, Filter magn = Filter::NEAREST, Filter mip = Filter::NEAREST, SamplerAddressMode addressMode = SamplerAddressMode::REPEAT);

	RENDERER_MODULE_INTERFACE void fillShaderModuleCreateInfo(const ShaderLibrary::ShaderModuleInfo& from, ShaderStageCreateInfo& to);

	//pipelineDesc points into this object (inline storage included), so it can't be copied or moved
	struct GraphicsPipelineStateDescHelper
	{
		GraphicsPipelineStateDescHelper() = default;
		YAPT_NOCOPY(GraphicsPipelineStateDescHelper);

		RENDERER_MODULE_INTERFACE GraphicsPipelineStateDescHelper& setDefaults(float width, float height, uint32_t blendTargetsCount = 1, bool blendEnable = false, uint32_t viewPortCount = 1);
		RENDERER_MODULE_INTERFACE GraphicsPipelineStateDescHelper& setupShaderStages(const ShaderLibrary::ShaderPipelineInfo* info);
		RENDERER_MODULE_INTERFACE GraphicsPipelineStateDescHelper& setVertexBufferDefinitions(const VertexBufferDefinition* vertexBufferDefinitions, size_t numberOfDefinitions);


		GraphicsPipelineStateDesc pipelineDesc = {};

		Vector<ShaderStageCreateInfo, 5> shaderStages;
		Vector<BlendTargetDescription, 8> blendTargetDescriptions;
		Vector<ViewPort, 1> viewports;
		Vector<ScissorRect, 1> scissors;
		BlendStateDescription blendStateDescription;
		DepthStencilStateDescription depthStencilState;
		RasterizerStateDescription rasterizerStateDescription;
		MultisampleStateDescription multisampleState;
	};


	

}