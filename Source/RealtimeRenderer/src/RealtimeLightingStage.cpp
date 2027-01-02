#include <RealtimeRenderer/RealtimeLightingStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/ShadowViewManager.h>
#include <RealtimeRenderer/ShadowAtlasStage.h>
#include <RealtimeRenderer/ShadowPoseStage.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>

namespace YAPT
{
	RealtimeLightingStage::RealtimeLightingStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, ShadowViewManager* shadowViews, const ShadowAtlasStage* shadowAtlas, RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_lightData(lightData),
		m_shadowViews(shadowViews),
		m_shadowAtlas(shadowAtlas),
		m_giData(giData),
		m_node(nullptr),
		m_sliceSlotCount(0),
		m_targets{},
		m_pushConstants{}
	{

	}

	RealtimeLightingStage::~RealtimeLightingStage()
	{

	}

	void RealtimeLightingStage::initialize(const InitializeData& data)
	{
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		StaticSamplerEntry samplers[] =
		{
			{"g_colorSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::ANISOTROPIC_REPEAT)},
			{"g_lutSampler", getRenderer()->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_CLAMP)}
		};

		const ShaderLibrary::ShaderPipelineInfo* pipelineInfo = getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeLighting");
		m_pass.init(getRenderer(), pipelineInfo, samplers, countOf(samplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_pass.getPipelineStateHelper().setDefaults(TargetCount);

		m_ambientVar = getRenderer()->getConcreteRendererConfiguration().getFloatVariable(RVARNAME_REALTIME_LIGHTING_AMBIENT);
		m_debugShadowLightVar = getRenderer()->getConcreteRendererConfiguration().getIntVariable(RVARNAME_REALTIME_DEBUG_SHADOWS_LIGHT);
		m_screenTraceVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_REFLECTIONS_SCREEN_TRACE);
		m_reflectionMaxRoughnessVar = getRenderer()->getConcreteRendererConfiguration().getFloatVariable(RVARNAME_REALTIME_REFLECTIONS_MAX_ROUGHNESS);
		m_normalBiasVar = getRenderer()->getConcreteRendererConfiguration().getFloatVariable(RVARNAME_REALTIME_SHADOWS_NORMAL_BIAS);
	}

	namespace
	{
		enum Slots
		{
			SLOT_DIFFUSE,
			SLOT_SPECULAR,
			SLOT_SHADING_INFO,
			SLOT_VISIBILITY,
			SLOT_VISIBLE_LIGHTS,
			SLOT_LIGHT_GRID,
			SLOT_SHADOW_TILE_REQUESTS,
			SLOT_SHADOW_TILE_HEADERS,
			SLOT_SHADOW_PAGE_TABLES,
			SLOT_SHADOW_PAGE_META,
			SLOT_SHADOW_VIEWS,
			SLOT_SHADOW_POSE_STATES,
			SLOT_GI_LIGHT,
			SLOT_GI_DIRECTION,
			SLOT_SHADOW_SLICE_0
		};

		const uint32_t SHADOW_SLICES_REGISTER = 50;
	}

	void RealtimeLightingStage::createNodes()
	{
		RenderGraphNodeSlotDefinition slotdefs[SLOT_SHADOW_SLICE_0 + SHADOW_MAX_POOL_SLICES] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				LightingFormat,
				RESOURCE_USAGE_RENDER_TARGET_TEXTURE,
				ACCESS_FLAGS_READ_WRITE,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				LightingFormat,
				RESOURCE_USAGE_RENDER_TARGET_TEXTURE,
				ACCESS_FLAGS_READ_WRITE,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ShadingInfoFormat,
				RESOURCE_USAGE_RENDER_TARGET_TEXTURE,
				ACCESS_FLAGS_READ_WRITE,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::UNKNOWN,
				RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ,
				SHADERSTAGE_FRAGMENT,
				1,
				1)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT, 1, 1)}
		};
		m_sliceSlotCount = m_shadowAtlas->getSliceCount();
		for (uint32_t slice = 0; slice < m_sliceSlotCount; ++slice)
		{
			slotdefs[SLOT_SHADOW_SLICE_0 + slice] = RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT, 1, 1);
		}

		m_node = getGraph()->createRenderNode(SLOT_SHADOW_SLICE_0 + m_sliceSlotCount, slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<RealtimeLightingStage*>(usrData)->execute(execContext);
			},
			this, "realtimeLighting");
	}

	void RealtimeLightingStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_pass.setRenderPass(m_node);
	}

	void RealtimeLightingStage::shutdown()
	{
		m_pass.deinit();
	}

	void RealtimeLightingStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		const char* const names[TargetCount] = { "Realtime Diffuse Lighting Target", "Realtime Specular Target", "Realtime Shading Info Target" };
		for (uint32_t i = 0; i < TargetCount; ++i)
		{
			RenderGraphResourceId resId = m_node->getRenderGraphResourceIdForSlot(SLOT_DIFFUSE + i);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1);
			m_targets[i] = data.resolutionDependantResourcesPool->requestTexture(textureDesc, names[i]);
			getGraph()->setRenderGraphResourceTexture(resId, m_targets[i]);
		}

		m_pass.setViewportSize(data.newRenderResolutionWidth, data.newRenderResolutionHeight);
		m_pass.createPsoIfRenderPassChanged();
	}

	JobHandle RealtimeLightingStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle RealtimeLightingStage::update(const UpdateData& data)
	{
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_VISIBILITY);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle lights = m_lightData->getLightsView();
		BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewDesc rawDesc;
		rawDesc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		BufferViewHandle visibleLights = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_VISIBLE_LIGHTS), rawDesc);
		BufferViewHandle lightGrid = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_LIGHT_GRID), rawDesc);
		BufferViewHandle tileRequests = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADOW_TILE_REQUESTS), rawDesc);
		BufferViewHandle tileHeaders = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADOW_TILE_HEADERS), rawDesc);
		BufferViewHandle pageTables = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADOW_PAGE_TABLES), rawDesc);
		BufferViewHandle pageMeta = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADOW_PAGE_META), rawDesc);
		BufferViewHandle shadowViews = ShadowPoseStage::getViewsView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADOW_VIEWS));
		BufferViewHandle poseStates = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADOW_POSE_STATES), rawDesc);
		BufferViewHandle lightShadowViews = m_shadowViews->getLightViewsView();
		BufferViewHandle giConstants = m_giData->getConstantsView();
		TextureViewHandle giLight = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_GI_LIGHT);
		TextureViewHandle giDirection = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_GI_DIRECTION);
		TextureViewHandle singleScatterAlbedoNoFresnel = getRenderer()->getCoreResources()->getMultiScatteringLUTs().getSingleScatterDirectionalAlbedoNoFresnel();
		TextureViewHandle singleAndMultiScatterAlbedo = getRenderer()->getCoreResources()->getMultiScatteringLUTs().getSingleAndMultiScatterDirectionalAlbedo();
		//every array element gets a view, the ones past the pool's slices the first slice's (never read)
		TextureViewHandle slices[SHADOW_MAX_POOL_SLICES];
		for (uint32_t slice = 0; slice < SHADOW_MAX_POOL_SLICES; ++slice)
		{
			slices[slice] = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SLOT_SHADOW_SLICE_0 + (slice < m_sliceSlotCount ? slice : 0));
		}

		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{5, 0, 1, DescriptorPtr(&lights)},
			{6, 0, 1, DescriptorPtr(&materialEntries)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{13, 0, 1, DescriptorPtr(&singleScatterAlbedoNoFresnel)},
			{15, 0, 1, DescriptorPtr(&singleAndMultiScatterAlbedo)},
			{27, 0, 1, DescriptorPtr(&visibleLights)},
			{28, 0, 1, DescriptorPtr(&shadowViews)},
			{29, 0, 1, DescriptorPtr(&lightShadowViews)},
			{31, 0, 1, DescriptorPtr(&tileRequests)},
			{32, 0, 1, DescriptorPtr(&tileHeaders)},
			{33, 0, 1, DescriptorPtr(&pageTables)},
			{34, 0, 1, DescriptorPtr(&pageMeta)},
			{58, 0, 1, DescriptorPtr(&lightGrid)},
			{59, 0, 1, DescriptorPtr(&poseStates)},
			{71, 0, 1, DescriptorPtr(&giConstants)},
			{72, 0, 1, DescriptorPtr(&giLight)},
			{73, 0, 1, DescriptorPtr(&giDirection)},
			{SHADOW_SLICES_REGISTER, 0, SHADOW_MAX_POOL_SLICES, DescriptorPtr(slices)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_pass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_pass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());

		m_pushConstants.lightCount = m_lightData->getLightCount();
		m_pushConstants.ambient = m_ambientVar.get();
		m_pushConstants.debugView = (uint32_t)m_sceneResources->getDebugView();
		m_pushConstants.debugShadowLight = (uint32_t)m_debugShadowLightVar.get();
		m_pushConstants.poolPageCount = m_shadowAtlas->getPoolPageCount();
		m_pushConstants.normalBias = m_normalBiasVar.get();
		m_pushConstants.reflectionsEnabled = m_screenTraceVar.get() != 0;
		m_pushConstants.reflectionMaxRoughness = m_reflectionMaxRoughnessVar.get();
		return {};
	}

	void RealtimeLightingStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		m_pass.drawFullscreenPass(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
	}

	RenderStageConnection RealtimeLightingStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn;
		switch (id)
		{
		case REALTIMELIGHTING_STAGE_CONNECTION_DIFFUSE:
			conn.node = m_node;
			conn.slot = SLOT_DIFFUSE;
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SPECULAR:
			conn.node = m_node;
			conn.slot = SLOT_SPECULAR;
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADING_INFO:
			conn.node = m_node;
			conn.slot = SLOT_SHADING_INFO;
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void RealtimeLightingStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case REALTIMELIGHTING_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBILITY);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_VISIBLE_LIGHTS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBLE_LIGHTS);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_LIGHT_GRID:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_LIGHT_GRID);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_REQUESTS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADOW_TILE_REQUESTS);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_HEADERS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADOW_TILE_HEADERS);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_TABLES:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADOW_PAGE_TABLES);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_META:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADOW_PAGE_META);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_VIEWS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADOW_VIEWS);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_POSE_STATES:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADOW_POSE_STATES);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_GI_LIGHT:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_GI_LIGHT);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_GI_DIRECTION:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_GI_DIRECTION);
			break;
		default:
			assert(id >= REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0 && id < REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0 + m_sliceSlotCount && "Stage connection id not recognized");
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_SHADOW_SLICE_0 + (id - REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0));
		}
	}
}
