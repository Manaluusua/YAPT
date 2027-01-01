#include <RealtimeRenderer/GIReferenceStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_LIGHT,
			SLOT_DIRECTION,
			SLOT_LIGHT_AVERAGE,
			SLOT_DIRECTION_AVERAGE,
			SLOT_VISIBILITY,
			SLOT_ENVIRONMENT
		};

		constexpr uint32_t TARGET_COUNT = SLOT_VISIBILITY;
	}

	GIReferenceStage::GIReferenceStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_lightData(lightData),
		m_giData(giData),
		m_node(nullptr),
		m_hasFullTextures(false),
		m_renderWidth(0),
		m_renderHeight(0)
	{

	}

	GIReferenceStage::~GIReferenceStage()
	{

	}

	bool GIReferenceStage::isSelected() const
	{
		return m_giData->getMode() == GI_MODE_REFERENCE;
	}

	void GIReferenceStage::initialize(const InitializeData& data)
	{
		if (!m_giData->isSupported())
		{
			return;
		}
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		StaticSamplerEntry samplers[] =
		{
			{"g_colorSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_REPEAT)}
		};
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeGIReference"), samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_pass.createPipelineState();
	}

	void GIReferenceStage::createNodes()
	{
		m_hasFullTextures = isSelected();

		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_UINT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA32_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA32_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
		};
		m_node = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<GIReferenceStage*>(usrData)->execute(execContext);
			},
			this, "giReference");
	}

	bool GIReferenceStage::needsRecompile()
	{
		return isSelected() != m_hasFullTextures;
	}

	void GIReferenceStage::shutdown()
	{
		if (m_giData->isSupported())
		{
			m_pass.deinit();
		}
	}

	void GIReferenceStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		const char* const names[TARGET_COUNT] = { "GI Reference Light", "GI Reference Direction", "GI Reference Light Average", "GI Reference Direction Average" };
		for (uint32_t i = 0; i < TARGET_COUNT; ++i)
		{
			RenderGraphResourceId resId = m_node->getRenderGraphResourceIdForSlot(SLOT_LIGHT + i);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, m_hasFullTextures ? m_renderWidth : 1, m_hasFullTextures ? m_renderHeight : 1, 1, 1);
			getGraph()->setRenderGraphResourceTexture(resId, data.resolutionDependantResourcesPool->requestTexture(textureDesc, names[i]));
		}
	}

	JobHandle GIReferenceStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle GIReferenceStage::update(const UpdateData& data)
	{
		return {};
	}

	void GIReferenceStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		//only known once the pipelines are recorded
		TopLevelAccelerationStructureHandle scene = getRenderer()->getSceneGpuData()->getTopLevelAccelerationStructure();
		if (!m_hasFullTextures || !m_giData->isRunning() || scene == YAPT_NULL_HANDLE)
		{
			return;
		}

		const size_t nodeIndex = m_node->getSortedIndex();
		TextureViewHandle light = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_LIGHT);
		TextureViewHandle direction = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_DIRECTION);
		TextureViewHandle lightAverage = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_LIGHT_AVERAGE);
		TextureViewHandle directionAverage = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_DIRECTION_AVERAGE);
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_VISIBILITY);
		TextureViewHandle environment = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_ENVIRONMENT);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle lights = m_lightData->getLightsView();
		BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		BufferViewHandle lightNodes = m_giData->getLightTree().getNodesView();
		BufferViewHandle lightIndices = m_giData->getLightTree().getIndicesView();
		BufferViewHandle instanceMotion = m_sceneResources->getInstanceMotion().getInstanceWordsView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{5, 0, 1, DescriptorPtr(&lights)},
			{6, 0, 1, DescriptorPtr(&materialEntries)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{65, 0, 1, DescriptorPtr(&instanceMotion)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{74, 0, 1, DescriptorPtr(&light)},
			{75, 0, 1, DescriptorPtr(&direction)},
			{76, 0, 1, DescriptorPtr(&lightAverage)},
			{77, 0, 1, DescriptorPtr(&directionAverage)},
			{78, 0, 1, DescriptorPtr(&scene)},
			{81, 0, 1, DescriptorPtr(&lightNodes)},
			{82, 0, 1, DescriptorPtr(&lightIndices)},
			{83, 0, 1, DescriptorPtr(&environment)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_pass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_pass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		m_pass.dispatch(execContext.cmdBuffer, (m_renderWidth + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, (m_renderHeight + GI_GROUP_SIZE - 1) / GI_GROUP_SIZE, 1);
	}

	RenderStageConnection GIReferenceStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case GIREFERENCE_STAGE_CONNECTION_LIGHT:
			conn = { m_node, SLOT_LIGHT };
			break;
		case GIREFERENCE_STAGE_CONNECTION_DIRECTION:
			conn = { m_node, SLOT_DIRECTION };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void GIReferenceStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case GIREFERENCE_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBILITY);
			break;
		case GIREFERENCE_STAGE_CONNECTION_ENVIRONMENT:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_ENVIRONMENT);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
