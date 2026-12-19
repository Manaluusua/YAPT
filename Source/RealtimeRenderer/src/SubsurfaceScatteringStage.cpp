#include <RealtimeRenderer/SubsurfaceScatteringStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <glm/gtc/constants.hpp>

namespace YAPT
{
	namespace
	{
		enum Slots
		{
			SLOT_OUTPUT,
			SLOT_LIGHTING,
			SLOT_SHADING_INFO,
			SLOT_DEPTH,
			SLOT_UNSCATTERED //vertical only
		};

		enum Passes
		{
			PASS_HORIZONTAL,
			PASS_VERTICAL
		};
	}

	SubsurfaceScatteringStage::SubsurfaceScatteringStage(RealtimeSceneResources* sceneResources)
		:m_sceneResources(sceneResources),
		m_nodes{},
		m_targets{},
		m_pushConstants{},
		m_enabled(false),
		m_renderWidth(0),
		m_renderHeight(0)
	{

	}

	SubsurfaceScatteringStage::~SubsurfaceScatteringStage()
	{

	}

	void SubsurfaceScatteringStage::setEnabled(bool enabled)
	{
		m_enabled = enabled;
	}

	//the integral of K0 from 0 to t, relative to the whole, is 1 - 2/pi * the integral of e^(-t / cos(phi)) over [0, pi/2].
	//The profile's two exponentials carry 1/4 and 3/4 of the energy
	float SubsurfaceScatteringStage::computeKernelCdf(float t)
	{
		const uint32_t STEPS = 1024;
		double remaining = 0.0;
		for (uint32_t i = 0; i < STEPS; ++i)
		{
			double secant = 1.0 / glm::cos((i + 0.5) / STEPS * glm::half_pi<double>());
			remaining += 0.25 * glm::exp(-t * secant) + 0.75 * glm::exp(-t * secant / 3.0);
		}
		return (float)(1.0 - remaining / STEPS);
	}

	void SubsurfaceScatteringStage::initialize(const InitializeData& data)
	{
		const char* const pipelineNames[PassCount] = { "realtimeSubsurfaceBlurHorizontal", "realtimeSubsurfaceBlurVertical" };
		for (uint32_t i = 0; i < PassCount; ++i)
		{
			m_passes[i].init(getRenderer(), getRenderer()->getShaderLibrary()->getShaderPipeline(pipelineNames[i]));
			m_passes[i].createPipelineState();
		}

		m_kernelConstants.init(data.pipelineLifetimeResources, "Realtime Subsurface Kernel");
		for (int i = 0; i < SUBSURFACE_KERNEL_CDF_SIZE; ++i)
		{
			float x = (float)i / (SUBSURFACE_KERNEL_CDF_SIZE - 1);
			m_kernelConstants.getData()->cdf[i / 4][i % 4] = computeKernelCdf(SUBSURFACE_KERNEL_EXTENT * x * x);
		}
		m_kernelConstants.flush();

		m_sampleCountVar = getRenderer()->getConcreteRendererConfiguration().getIntVariable(RVARNAME_REALTIME_SUBSURFACE_SAMPLE_COUNT);
	}

	void SubsurfaceScatteringStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		const RenderGraphTextureSlotDefinition input(ResourceDimension::TEXTURE_2D, ResourceFormat::UNKNOWN, RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE, 1, 1);
		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::RGBA16_SFLOAT, RESOURCE_USAGE_STORAGE_TEXTURE, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE, 1, 1)},
			{input},
			{input},
			{input},
			{input}
		};

		m_nodes[PASS_HORIZONTAL] = graph->createComputeNode(SLOT_UNSCATTERED, slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<SubsurfaceScatteringStage*>(usrData)->execute(PASS_HORIZONTAL, execContext);
			},
			this, "subsurfaceBlurHorizontalNode");
		m_nodes[PASS_VERTICAL] = graph->createComputeNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<SubsurfaceScatteringStage*>(usrData)->execute(PASS_VERTICAL, execContext);
			},
			this, "subsurfaceBlurVerticalNode");

		graph->createEdge(m_nodes[PASS_HORIZONTAL], SLOT_OUTPUT, m_nodes[PASS_VERTICAL], SLOT_LIGHTING);
	}

	void SubsurfaceScatteringStage::shutdown()
	{
		for (PostProcessComputePassUtility& pass : m_passes)
		{
			pass.deinit();
		}
	}

	void SubsurfaceScatteringStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		const char* const names[PassCount] = { "Realtime Subsurface Horizontal Target", "Realtime Scattered Diffuse Target" };
		for (uint32_t i = 0; i < PassCount; ++i)
		{
			RenderGraphResourceId resId = m_nodes[i]->getRenderGraphResourceIdForSlot(SLOT_OUTPUT);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1);
			m_targets[i] = data.resolutionDependantResourcesPool->requestTexture(textureDesc, names[i]);
			getGraph()->setRenderGraphResourceTexture(resId, m_targets[i]);
		}
		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;
	}

	JobHandle SubsurfaceScatteringStage::prepare(const PrepareData& data)
	{
		return {};
	}

	JobHandle SubsurfaceScatteringStage::update(const UpdateData& data)
	{
		if (!m_enabled)
		{
			return {};
		}
		m_pushConstants.maxSamplesPerSide = (uint32_t)glm::max((glm::min(m_sampleCountVar.get(), SUBSURFACE_MAX_SAMPLES) - 1) / 2, 1);

		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle matMeshIndices = m_sceneResources->getInstanceData().getMaterialAndMeshIndicesBufferView();
		BufferViewHandle materialEntries = m_sceneResources->getMaterialManager()->getBufferViewHandle();
		for (uint32_t i = 0; i < PassCount; ++i)
		{
			size_t nodeIndex = m_nodes[i]->getSortedIndex();
			TextureViewHandle output = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_OUTPUT);
			TextureViewHandle lighting = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_LIGHTING);
			TextureViewHandle shadingInfo = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_SHADING_INFO);
			TextureViewHandle depth = getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_DEPTH);
			TextureViewHandle unscattered = i == PASS_VERTICAL ? getGraph()->getTextureViewFromNodeSlot(nodeIndex, SLOT_UNSCATTERED) : lighting;

			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(&viewConstants)},
				{1, 0, 1, DescriptorPtr(m_kernelConstants.getViewPtr())},
				{2, 0, 1, DescriptorPtr(&lighting)},
				{4, 0, 1, DescriptorPtr(&matMeshIndices)},
				{5, 0, 1, DescriptorPtr(&shadingInfo)},
				{6, 0, 1, DescriptorPtr(&materialEntries)},
				{10, 0, 1, DescriptorPtr(&depth)},
				{26, 0, 1, DescriptorPtr(&output)},
				{27, 0, 1, DescriptorPtr(&unscattered)}
			};
			m_passes[i].reserveAndUpdateDescriptorSet(0, updates, i == PASS_VERTICAL ? countOf(updates) : countOf(updates) - 1);
		}
		return {};
	}

	void SubsurfaceScatteringStage::execute(uint32_t passIndex, const RenderGraphNodeExecutionContext& execContext)
	{
		if (!m_enabled)
		{
			return;
		}
		uint32_t groupsX = (m_renderWidth + SUBSURFACE_BLUR_GROUP_SIZE - 1) / SUBSURFACE_BLUR_GROUP_SIZE;
		uint32_t groupsY = (m_renderHeight + SUBSURFACE_BLUR_GROUP_SIZE - 1) / SUBSURFACE_BLUR_GROUP_SIZE;
		m_passes[passIndex].bindForDispatch(execContext.cmdBuffer);
		m_passes[passIndex].pushConstants(execContext.cmdBuffer, &m_pushConstants, sizeof(m_pushConstants));
		Gfx::dispatch(getRenderer()->getGfxHandle(), execContext.cmdBuffer, groupsX, groupsY, 1);
	}

	RenderStageConnection SubsurfaceScatteringStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case SUBSURFACESCATTERING_STAGE_CONNECTION_SCATTERED_DIFFUSE:
			conn = { m_nodes[PASS_VERTICAL], SLOT_OUTPUT };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void SubsurfaceScatteringStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case SUBSURFACESCATTERING_STAGE_CONNECTION_DIFFUSE:
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[PASS_HORIZONTAL], SLOT_LIGHTING);
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[PASS_VERTICAL], SLOT_UNSCATTERED);
			break;
		case SUBSURFACESCATTERING_STAGE_CONNECTION_SHADING_INFO:
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[PASS_HORIZONTAL], SLOT_SHADING_INFO);
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[PASS_VERTICAL], SLOT_SHADING_INFO);
			break;
		case SUBSURFACESCATTERING_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[PASS_HORIZONTAL], SLOT_DEPTH);
			getGraph()->createEdge(connection.node, connection.slot, m_nodes[PASS_VERTICAL], SLOT_DEPTH);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
