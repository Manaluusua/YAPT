#include <RealtimeRenderer/RealtimeSurfaceStage.h>
#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <realtime/motionTypes.h>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_CURRENT,
			SLOT_PREVIOUS, //not read by the pass itself. All readers get their edge from here
			SLOT_VISIBILITY,
			SLOT_DEPTH
		};
	}

	RealtimeSurfaceStage::RealtimeSurfaceStage(RealtimeSceneResources* sceneResources, const RealtimeGIData* giData)
		:m_sceneResources(sceneResources),
		m_giData(giData),
		m_node(nullptr),
		m_textures{},
		m_current(0),
		m_isUsed(false),
		m_running(false),
		m_giRan(false),
		m_renderWidth(0),
		m_renderHeight(0)
	{

	}

	RealtimeSurfaceStage::~RealtimeSurfaceStage()
	{

	}

	bool RealtimeSurfaceStage::isNeededInEveryFrame() const
	{
		return m_debugViewVar.get() == REALTIME_DEBUG_VIEW_OPTION_REPROJECTION || m_screenTraceVar.get() != 0;
	}

	bool RealtimeSurfaceStage::hasUsers() const
	{
		return m_giData->getMode() != GI_MODE_OFF || isNeededInEveryFrame();
	}

	void RealtimeSurfaceStage::initialize(const InitializeData& data)
	{
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		m_pass.init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline("realtimeSurfaceHistory"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_pass.createPipelineState();
		m_debugViewVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_VIEW);
		m_screenTraceVar = getRenderer()->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_REFLECTIONS_SCREEN_TRACE);
	}

	void RealtimeSurfaceStage::createNodes()
	{
		m_isUsed = hasUsers();

		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RG32_UINT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RG32_UINT, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE | SHADERSTAGE_FRAGMENT, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)},
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1)}
		};
		m_node = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<RealtimeSurfaceStage*>(usrData)->execute(execContext);
			},
			this, "surfaceHistory");
	}

	bool RealtimeSurfaceStage::needsRecompile()
	{
		return hasUsers() != m_isUsed;
	}

	void RealtimeSurfaceStage::shutdown()
	{
		m_pass.deinit();
	}

	void RealtimeSurfaceStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		//both are written and sampled in turns
		const ResourceUsage usage = RESOURCE_USAGE_STORAGE_TEXTURE | RESOURCE_USAGE_SAMPLED_TEXTURE;
		const TextureDesc desc(ResourceDimension::TEXTURE_2D, ResourceFormat::RG32_UINT, usage, m_isUsed ? m_renderWidth : 1, m_isUsed ? m_renderHeight : 1, 1, 1);
		const char* const names[] = { "Realtime Surfaces 0", "Realtime Surfaces 1" };
		for (int i = 0; i < countOf(m_textures); ++i)
		{
			m_textures[i] = data.resolutionDependantResourcesPool->requestTexture(desc, names[i]);
		}
		bindTextures();
	}

	void RealtimeSurfaceStage::bindTextures()
	{
		getGraph()->setRenderGraphResourceTexture(m_node->getRenderGraphResourceIdForSlot(SLOT_CURRENT), m_textures[m_current]);
		getGraph()->setRenderGraphResourceTexture(m_node->getRenderGraphResourceIdForSlot(SLOT_PREVIOUS), m_textures[1 - m_current]);
	}

	JobHandle RealtimeSurfaceStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle RealtimeSurfaceStage::update(const UpdateData& data)
	{
		const bool giRuns = m_giData->isRunning();
		m_running = m_isUsed && (giRuns || m_giRan || isNeededInEveryFrame());
		m_giRan = giRuns;
		if (!m_running)
		{
			return {};
		}
		m_current = 1 - m_current;
		bindTextures();

		const size_t nodeIndex = m_node->getSortedIndex();
		TextureViewHandle surfaces = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_CURRENT);
		TextureViewHandle visibility = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_VISIBILITY);
		TextureViewHandle depth = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_DEPTH);
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = m_sceneResources->getInstanceData().getTransformsBufferView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{2, 0, 1, DescriptorPtr(&visibility)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
			{10, 0, 1, DescriptorPtr(&depth)},
			{70, 0, 1, DescriptorPtr(&surfaces)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		m_pass.setExternallyOwnedDescriptorSet(1, getRenderer()->getTextureManager()->getTextureArrayDescSet());
		m_pass.setExternallyOwnedDescriptorSet(2, getRenderer()->getBufferManager()->getBufferArrayDescSet());
		return {};
	}

	void RealtimeSurfaceStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_running)
		{
			m_pass.dispatch(execContext.cmdBuffer, (m_renderWidth + MOTION_GROUP_SIZE - 1) / MOTION_GROUP_SIZE, (m_renderHeight + MOTION_GROUP_SIZE - 1) / MOTION_GROUP_SIZE, 1);
		}
	}

	RenderStageConnection RealtimeSurfaceStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case REALTIMESURFACE_STAGE_CONNECTION_CURRENT:
			conn = { m_node, SLOT_CURRENT };
			break;
		case REALTIMESURFACE_STAGE_CONNECTION_PREVIOUS:
			conn = { m_node, SLOT_PREVIOUS };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void RealtimeSurfaceStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case REALTIMESURFACE_STAGE_CONNECTION_VISIBILITY:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_VISIBILITY);
			break;
		case REALTIMESURFACE_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_node, SLOT_DEPTH);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
