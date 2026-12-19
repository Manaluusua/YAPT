#include <RealtimeRenderer/RealtimeLightingStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeLightData.h>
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
	RealtimeLightingStage::RealtimeLightingStage(RealtimeSceneResources* sceneResources, RealtimeLightData* lightData, ShadowViewManager* shadowViews, const ShadowAtlasStage* shadowAtlas)
		:m_sceneResources(sceneResources),
		m_lightData(lightData),
		m_shadowViews(shadowViews),
		m_shadowAtlas(shadowAtlas),
		m_node(nullptr),
		m_sliceSlotCount(0),
		m_colorTarget(YAPT_NULL_HANDLE),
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
		m_pass.getPipelineStateHelper().setDefaults();

		m_ambientVar = getRenderer()->getConcreteRendererConfiguration().getFloatVariable(RVARNAME_REALTIME_LIGHTING_AMBIENT);
		m_debugShadowLightVar = getRenderer()->getConcreteRendererConfiguration().getIntVariable(RVARNAME_REALTIME_DEBUG_SHADOWS_LIGHT);
		m_normalBiasVar = getRenderer()->getConcreteRendererConfiguration().getFloatVariable(RVARNAME_REALTIME_SHADOWS_NORMAL_BIAS);
	}

	namespace
	{
		const size_t SHADOW_SLICE_FIRST_SLOT = 9;
		const uint32_t SHADOW_SLICES_REGISTER = 50;
	}

	void RealtimeLightingStage::createNodes()
	{
		RenderGraphNodeSlotDefinition slotdefs[SHADOW_SLICE_FIRST_SLOT + SHADOW_MAX_POOL_SLICES] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ColorFormat,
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
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT)}
		};
		m_sliceSlotCount = m_shadowAtlas->getSliceCount();
		for (uint32_t slice = 0; slice < m_sliceSlotCount; ++slice)
		{
			slotdefs[SHADOW_SLICE_FIRST_SLOT + slice] = RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE,
				ACCESS_FLAGS_READ, SHADERSTAGE_FRAGMENT, 1, 1);
		}

		m_node = getGraph()->createRenderNode(SHADOW_SLICE_FIRST_SLOT + m_sliceSlotCount, slotdefs, []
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
		RenderGraphResourceId renderTargetResId = m_node->getRenderGraphResourceIdForSlot(0);
		const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(renderTargetResId);

		TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1);
		m_colorTarget = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Realtime Lighting Target");
		getGraph()->setRenderGraphResourceTexture(renderTargetResId, m_colorTarget);

		m_pass.setViewportSize(data.newRenderResolutionWidth, data.newRenderResolutionHeight);
		m_pass.createPsoIfRenderPassChanged();
	}

	JobHandle RealtimeLightingStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle RealtimeLightingStage::update(const UpdateData& data)
	{
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), 1);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle lights = m_lightData->getLightsView();
		BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		BufferViewDesc rawDesc;
		rawDesc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		BufferViewHandle visibleLights = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), 2), rawDesc);
		BufferViewHandle tileRequests = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), 3), rawDesc);
		BufferViewHandle tileHeaders = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), 4), rawDesc);
		BufferViewHandle pageTables = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), 5), rawDesc);
		BufferViewHandle pageMeta = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), 6), rawDesc);
		BufferViewHandle shadowViews = ShadowPoseStage::getViewsView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), 7));
		BufferViewHandle poseStates = Gfx::getBufferView(getRenderer()->getGfxHandle(), getGraph()->getBufferFromNodeSlot(m_node->getSortedIndex(), 8), rawDesc);
		BufferViewHandle lightShadowViews = m_shadowViews->getLightViewsView();
		TextureViewHandle singleScatterAlbedoNoFresnel = getRenderer()->getCoreResources()->getMultiScatteringLUTs().getSingleScatterDirectionalAlbedoNoFresnel();
		TextureViewHandle singleAndMultiScatterAlbedo = getRenderer()->getCoreResources()->getMultiScatteringLUTs().getSingleAndMultiScatterDirectionalAlbedo();
		//every array element gets a view, the ones past the pool's slices the first slice's (never read)
		TextureViewHandle slices[SHADOW_MAX_POOL_SLICES];
		for (uint32_t slice = 0; slice < SHADOW_MAX_POOL_SLICES; ++slice)
		{
			slices[slice] = getGraph()->getTextureViewFromNodeSlot(m_node->getSortedIndex(), SHADOW_SLICE_FIRST_SLOT + (slice < m_sliceSlotCount ? slice : 0));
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
			{59, 0, 1, DescriptorPtr(&poseStates)},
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
		case REALTIMELIGHTING_STAGE_CONNECTION_COLOR:
			conn.node = m_node;
			conn.slot = 0;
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
			getGraph()->createEdge(connection.node, connection.slot, m_node, 1);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_VISIBLE_LIGHTS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, 2);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_REQUESTS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, 3);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_TILE_HEADERS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, 4);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_TABLES:
			getGraph()->createEdge(connection.node, connection.slot, m_node, 5);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_PAGE_META:
			getGraph()->createEdge(connection.node, connection.slot, m_node, 6);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_VIEWS:
			getGraph()->createEdge(connection.node, connection.slot, m_node, 7);
			break;
		case REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_POSE_STATES:
			getGraph()->createEdge(connection.node, connection.slot, m_node, 8);
			break;
		default:
			assert(id >= REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0 && id < REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0 + m_sliceSlotCount && "Stage connection id not recognized");
			getGraph()->createEdge(connection.node, connection.slot, m_node, SHADOW_SLICE_FIRST_SLOT + (id - REALTIMELIGHTING_STAGE_CONNECTION_SHADOW_SLICE_0));
		}
	}
}
