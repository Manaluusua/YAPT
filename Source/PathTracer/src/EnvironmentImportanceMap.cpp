#include <PathTracer/EnvironmentImportanceMap.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <pathtracer/raytracing/environmentImportanceTypes.h>

namespace YAPT
{
	static_assert((ENVIRONMENT_IMPORTANCE_SIZE >> (ENVIRONMENT_IMPORTANCE_MIPS - 1)) == 1);
	static_assert((ENVIRONMENT_IMPORTANCE_TILE_SIZE >> (ENVIRONMENT_IMPORTANCE_TILE_MIPS - 1)) == 1);
	static_assert(ENVIRONMENT_IMPORTANCE_COARSE_MIP == ENVIRONMENT_IMPORTANCE_TILE_MIPS - 1);
	static_assert(ENVIRONMENT_IMPORTANCE_COARSE_MIP + ENVIRONMENT_IMPORTANCE_TILE_MIPS == ENVIRONMENT_IMPORTANCE_MIPS);

	namespace
	{
		constexpr size_t SLOT_MAP = 0;
		constexpr uint32_t FIRST_MIPS[] = { 0, ENVIRONMENT_IMPORTANCE_COARSE_MIP };
		constexpr const char* PASS_NAMES[] = { "environmentImportance", "environmentImportanceCoarse" };

		RenderGraphTextureSlotDefinition makeSlotDefinition(ResourceUsage usage, AccessFlags access, ShaderStages shaderStages)
		{
			return RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_SFLOAT, usage, access, shaderStages, ENVIRONMENT_IMPORTANCE_MIPS, 1);
		}
	}

	EnvironmentImportanceMap::EnvironmentImportanceMap()
		:m_renderer(nullptr),
		m_graph(nullptr),
		m_nodes{},
		m_texture(YAPT_NULL_HANDLE),
		m_view(YAPT_NULL_HANDLE),
		m_raytraceConstants(YAPT_NULL_HANDLE),
		m_builtEnvironment(nullptr),
		m_builtUploadVersion(0),
		m_isBuilt(false),
		m_runs(false)
	{

	}

	EnvironmentImportanceMap::~EnvironmentImportanceMap()
	{

	}

	void EnvironmentImportanceMap::initialize(CRenderer* renderer, RenderGraph* graph)
	{
		m_renderer = renderer;
		m_graph = graph;
		m_skyboxVar = renderer->getConcreteRendererConfiguration().getTextureVariable(RVARNAME_SKYBOX);

		BindlessTextureManager* texMngr = renderer->getTextureManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()}
		};
		StaticSamplerEntry samplers[] =
		{
			{"g_colorSampler", renderer->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_REPEAT)}
		};
		ShaderLibrary* shaders = renderer->getShaderLibrary();
		m_passes[PASS_FINE].init(renderer, shaders->getShaderPipeline(PASS_NAMES[PASS_FINE]), samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_passes[PASS_COARSE].init(renderer, shaders->getShaderPipeline(PASS_NAMES[PASS_COARSE]));
		for (PostProcessComputePassUtility& pass : m_passes)
		{
			pass.createPipelineState();
		}
	}

	void EnvironmentImportanceMap::createNodes()
	{
		RenderGraphNodeSlotDefinition fineSlots[] = { makeSlotDefinition(RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE) };
		m_nodes[PASS_FINE] = m_graph->createComputeNode(countOf(fineSlots), fineSlots, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<EnvironmentImportanceMap*>(usrData)->execute(PASS_FINE, execContext);
			},
			this, PASS_NAMES[PASS_FINE]);

		RenderGraphNodeSlotDefinition coarseSlots[] = { makeSlotDefinition(RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE) };
		m_nodes[PASS_COARSE] = m_graph->createComputeNode(countOf(coarseSlots), coarseSlots, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<EnvironmentImportanceMap*>(usrData)->execute(PASS_COARSE, execContext);
			},
			this, PASS_NAMES[PASS_COARSE]);

		m_graph->createEdge(m_nodes[PASS_FINE], SLOT_MAP, m_nodes[PASS_COARSE], SLOT_MAP);
	}

	RenderGraphNodeSlotDefinition EnvironmentImportanceMap::getReaderSlotDefinition(ShaderStages shaderStages)
	{
		return makeSlotDefinition(RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, shaderStages);
	}

	void EnvironmentImportanceMap::connectReader(RenderGraphNode* reader, size_t slot)
	{
		m_graph->createEdge(m_nodes[PASS_COARSE], SLOT_MAP, reader, slot);
	}

	void EnvironmentImportanceMap::shutdown()
	{
		for (PostProcessComputePassUtility& pass : m_passes)
		{
			pass.deinit();
		}
	}

	void EnvironmentImportanceMap::onRenderResolutionChanged(const RenderStage::RenderResolutionDependantResourcesData& data)
	{
		RenderGraphResourceId resId = m_nodes[PASS_FINE]->getRenderGraphResourceIdForSlot(SLOT_MAP);
		const RenderGraphResourceDescription& desc = m_graph->getRenderGraphResourceDescription(resId);
		TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, ENVIRONMENT_IMPORTANCE_SIZE, ENVIRONMENT_IMPORTANCE_SIZE, ENVIRONMENT_IMPORTANCE_MIPS, 1);
		TextureHandle texture = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Environment Importance");
		m_graph->setRenderGraphResourceTexture(resId, texture);
		if (texture == m_texture)
		{
			return;
		}
		m_texture = texture;
		m_isBuilt = false;

		TextureViewDesc viewDesc;
		viewDesc.format = ResourceFormat::R32_SFLOAT;
		viewDesc.resourceUsage = RESOURCE_USAGE_SAMPLED_TEXTURE;
		viewDesc.dimensions = ResourceDimension::TEXTURE_2D;
		m_view = Gfx::getTextureView(m_renderer->getGfxHandle(), m_texture, viewDesc);
	}

	void EnvironmentImportanceMap::update(BufferViewHandle raytraceConstants)
	{
		const Texture* environment = m_skyboxVar.get();
		const uint64_t uploadVersion = m_renderer->getTextureManager()->getUploadVersion();
		m_runs = !m_isBuilt || environment != m_builtEnvironment || uploadVersion != m_builtUploadVersion;
		m_builtEnvironment = environment;
		m_builtUploadVersion = uploadVersion;
		m_isBuilt = true;
		m_raytraceConstants = raytraceConstants;
	}

	void EnvironmentImportanceMap::execute(Pass pass, const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_runs)
		{
			return;
		}

		TextureViewHandle mips[ENVIRONMENT_IMPORTANCE_TILE_MIPS];
		for (uint32_t i = 0; i < ENVIRONMENT_IMPORTANCE_TILE_MIPS; ++i)
		{
			TextureViewDesc mipDesc;
			mipDesc.format = ResourceFormat::R32_SFLOAT;
			mipDesc.resourceUsage = RESOURCE_USAGE_STORAGE_TEXTURE;
			mipDesc.dimensions = ResourceDimension::TEXTURE_2D;
			mipDesc.mipOffset = FIRST_MIPS[pass] + i;
			mipDesc.mipCount = 1;
			mips[i] = Gfx::getTextureView(m_renderer->getGfxHandle(), m_texture, mipDesc);
		}

		if (pass == PASS_FINE)
		{
			DescriptorSetUpdate updates[] = {
				{1, 0, 1, DescriptorPtr(&m_raytraceConstants)},
				{28, 0, ENVIRONMENT_IMPORTANCE_TILE_MIPS, DescriptorPtr(mips)}
			};
			m_passes[pass].reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
			m_passes[pass].setExternallyOwnedDescriptorSet(1, m_renderer->getTextureManager()->getTextureArrayDescSet());
		}
		else
		{
			DescriptorSetUpdate updates[] = {
				{28, 0, ENVIRONMENT_IMPORTANCE_TILE_MIPS, DescriptorPtr(mips)}
			};
			m_passes[pass].reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}

		const uint32_t groups = (ENVIRONMENT_IMPORTANCE_SIZE >> FIRST_MIPS[pass]) / ENVIRONMENT_IMPORTANCE_TILE_SIZE;
		m_passes[pass].dispatch(execContext.cmdBuffer, groups, groups, 1);
	}
}
