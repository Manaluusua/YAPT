#include <RealtimeRenderer/GIEnvironmentStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_TARGET,
			SLOT_FINE_MAP //only PASS_AVERAGE
		};

		constexpr uint32_t PASS_SIZES[] = { GI_ENVIRONMENT_FINE_SIZE, GI_ENVIRONMENT_SIZE };
	}

	GIEnvironmentStage::GIEnvironmentStage(RealtimeGIData* giData)
		:m_giData(giData),
		m_nodes{},
		m_averagedEnvironment(nullptr),
		m_averagedVersion(0),
		m_hasFullTextures(false),
		m_runs(false)
	{

	}

	GIEnvironmentStage::~GIEnvironmentStage()
	{

	}

	bool GIEnvironmentStage::isSelected() const
	{
		return m_giData->getMode() != GI_MODE_OFF;
	}

	void GIEnvironmentStage::initialize(const InitializeData& data)
	{
		if (!m_giData->isSupported())
		{
			return;
		}
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()}
		};
		StaticSamplerEntry samplers[] =
		{
			{"g_colorSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_REPEAT)}
		};
		ShaderLibrary* shaders = getRenderer()->getShaderLibrary();
		m_passes[PASS_FINE].init(getRenderer(), shaders->getShaderPipeline("realtimeGIEnvironment"), samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_passes[PASS_AVERAGE].init(getRenderer(), shaders->getShaderPipeline("realtimeGIEnvironmentAverage"));
		for (PostProcessComputePassUtility& pass : m_passes)
		{
			pass.createPipelineState();
		}
	}

	void GIEnvironmentStage::createNodes()
	{
		m_hasFullTextures = isSelected();

		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA32_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
		};
		m_nodes[PASS_FINE] = getGraph()->createComputeNode(SLOT_TARGET + 1, slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<GIEnvironmentStage*>(usrData)->execute(PASS_FINE, execContext);
			},
			this, "giEnvironment");
		m_nodes[PASS_AVERAGE] = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<GIEnvironmentStage*>(usrData)->execute(PASS_AVERAGE, execContext);
			},
			this, "giEnvironmentAverage");
		getGraph()->createEdge(m_nodes[PASS_FINE], SLOT_TARGET, m_nodes[PASS_AVERAGE], SLOT_FINE_MAP);
	}

	bool GIEnvironmentStage::needsRecompile()
	{
		return isSelected() != m_hasFullTextures;
	}

	void GIEnvironmentStage::shutdown()
	{
		if (m_giData->isSupported())
		{
			for (PostProcessComputePassUtility& pass : m_passes)
			{
				pass.deinit();
			}
		}
	}

	void GIEnvironmentStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		const char* const names[PASS_COUNT] = { "GI Environment Fine", "GI Environment Average" };
		for (uint32_t i = 0; i < PASS_COUNT; ++i)
		{
			RenderGraphResourceId resId = m_nodes[i]->getRenderGraphResourceIdForSlot(SLOT_TARGET);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			const uint32_t size = m_hasFullTextures ? PASS_SIZES[i] : 1;
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, size, size, 1, 1);
			getGraph()->setRenderGraphResourceTexture(resId, data.resolutionDependantResourcesPool->requestTexture(textureDesc, names[i]));
		}
		m_averagedEnvironment = nullptr;
	}

	JobHandle GIEnvironmentStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle GIEnvironmentStage::update(const UpdateData& data)
	{
		const Texture* environment = m_hasFullTextures ? m_giData->getEnvironment() : nullptr;
		const uint64_t version = getRenderer()->getTextureManager()->getUploadVersion();
		m_runs = environment != nullptr && (environment != m_averagedEnvironment || version != m_averagedVersion || !m_giData->hasHistory());
		m_averagedEnvironment = environment;
		m_averagedVersion = version;
		return {};
	}

	void GIEnvironmentStage::execute(Pass pass, const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_runs)
		{
			return;
		}

		TextureViewHandle target = getGraph()->getTextureViewFromNodeSlot(m_nodes[pass]->getSortedIndex(), SLOT_TARGET);
		if (pass == PASS_FINE)
		{
			BufferViewHandle giConstants = m_giData->getConstantsView();
			DescriptorSetUpdate updates[] = {
				{71, 0, 1, DescriptorPtr(&giConstants)},
				{84, 0, 1, DescriptorPtr(&target)}
			};
			m_passes[pass].reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
			m_passes[pass].setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		}
		else
		{
			TextureViewHandle fineMap = getGraph()->getTextureViewFromNodeSlot(m_nodes[pass]->getSortedIndex(), SLOT_FINE_MAP);
			DescriptorSetUpdate updates[] = {
				{84, 0, 1, DescriptorPtr(&target)},
				{85, 0, 1, DescriptorPtr(&fineMap)}
			};
			m_passes[pass].reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		m_passes[pass].dispatch(execContext.cmdBuffer, PASS_SIZES[pass] / GI_GROUP_SIZE, PASS_SIZES[pass] / GI_GROUP_SIZE, 1);
	}

	RenderStageConnection GIEnvironmentStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case GIENVIRONMENT_STAGE_CONNECTION_AVERAGE:
			conn = { m_nodes[PASS_AVERAGE], SLOT_TARGET };
			break;
		case GIENVIRONMENT_STAGE_CONNECTION_FINE:
			conn = { m_nodes[PASS_FINE], SLOT_TARGET };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void GIEnvironmentStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		assert(false && "Stage connection id not recognized");
	}
}
