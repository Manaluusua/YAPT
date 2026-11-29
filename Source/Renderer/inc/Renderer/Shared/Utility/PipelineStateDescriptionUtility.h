#pragma once

#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Common/CommonUtilities.h>
#include <Renderer/Shared/Utility/ShaderLoader.h>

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

	RENDERER_MODULE_INTERFACE void fillShaderModuleCreateInfo(const ShaderLoader::ShaderModuleInfo& from, ShaderStageCreateInfo& to);

	//pipelineDesc points into this object's own arrays, so it can't be copied or moved
	struct GraphicsPipelineStateDescHelper
	{
		static constexpr uint32_t MAX_SHADER_STAGES = 5;
		static constexpr uint32_t MAX_BLEND_TARGETS = 8;
		static constexpr uint32_t MAX_VIEWPORTS = 16;

		GraphicsPipelineStateDescHelper() = default;
		YAPT_NOCOPY(GraphicsPipelineStateDescHelper);

		RENDERER_MODULE_INTERFACE GraphicsPipelineStateDescHelper& setDefaults(float width, float height, uint32_t blendTargetsCount = 1, bool blendEnable = false, uint32_t viewPortCount = 1);
		RENDERER_MODULE_INTERFACE GraphicsPipelineStateDescHelper& setupShaderStages(const ShaderLoader::ShaderPipelineInfo* info);
		RENDERER_MODULE_INTERFACE GraphicsPipelineStateDescHelper& setVertexBufferDefinitions(const VertexBufferDefinition* vertexBufferDefinitions, size_t numberOfDefinitions);


		GraphicsPipelineStateDesc pipelineDesc;

		ShaderStageCreateInfo shaderStages[MAX_SHADER_STAGES];
		BlendTargetDescription blendTargetDescriptions[MAX_BLEND_TARGETS];
		ViewPort viewports[MAX_VIEWPORTS];
		ScissorRect scissors[MAX_VIEWPORTS];
		BlendStateDescription blendStateDescription;
		DepthStencilStateDescription depthStencilState;
		RasterizerStateDescription rasterizerStateDescription;
		MultisampleStateDescription multisampleState;
	};


	

}