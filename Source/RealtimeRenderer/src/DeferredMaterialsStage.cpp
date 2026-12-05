#include <RealtimeRenderer/DeferredMaterialsStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <cullingTypes.h>

namespace YAPT
{
	static const ClearValue s_VisibilityClear = ClearValue(0.f, 0.f, 0.f, 0.f);
	static const ClearValue s_DepthClear = ClearValue(1.0f, 0);

	namespace
	{
		enum BuildDrawsSlots
		{
			BUILD_SLOT_VISIBLE_MESHLETS,
			BUILD_SLOT_VISIBLE_MESHLETS_ARGS,
			BUILD_SLOT_MESHLET_RECORDS,
			BUILD_SLOT_DRAW_ARGS,
			BUILD_SLOT_DRAW_INSTANCES
		};

		enum RenderSlots
		{
			RENDER_SLOT_VISIBILITY,
			RENDER_SLOT_DEPTH,
			RENDER_SLOT_DRAW_ARGS,
			RENDER_SLOT_DRAW_INSTANCES,
			RENDER_SLOT_DRAW_COUNT
		};

		const uint32_t MIN_DRAW_CAPACITY = 1024;
		//per draw, read through the instance rate attribute: instance index, first index of the meshlet
		const uint32_t DRAW_DATA_SIZE = 2 * sizeof(uint32_t);

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}
	}

	DeferredMaterialsStage::DeferredMaterialsStage(RealtimeSceneResources* sceneResources)
		:m_sceneResources(sceneResources),
		m_buildDrawsNode(nullptr),
		m_renderNode(nullptr),
		m_drawCapacity(0),
		m_drawInstancesView(YAPT_NULL_HANDLE),
		m_drawCountBuffer(YAPT_NULL_HANDLE),
		m_visibilityTarget(YAPT_NULL_HANDLE),
		m_depthTarget(YAPT_NULL_HANDLE),
		m_pso(YAPT_NULL_HANDLE),
		m_descSet(YAPT_NULL_HANDLE),
		m_psoRenderPassSignature(0)
	{

	}

	DeferredMaterialsStage::~DeferredMaterialsStage()
	{

	}

	void DeferredMaterialsStage::initialize(const InitializeData& data)
	{
		ShaderLibrary* loader = getRenderer()->getShaderLibrary();
		const ShaderLibrary::ShaderPipelineInfo* pipelineInfo = loader->getShaderPipeline("realtimeDeferredMaterials");

		m_layout.initFromShaderReflection(getRenderer()->getGfxHandle(), pipelineInfo->reflection);
		{
			BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
			BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
			const DescriptorSetLayoutBinding& bindingTex = texMngr->getBindingDefinition();
			const DescriptorSetLayoutBinding& bindingBuff = buffMngr->getBindingDefinition();
			m_layout.setExplicitDescriptorSetLayout(1, &bindingTex, 1, texMngr->getLayout());
			m_layout.setExplicitDescriptorSetLayout(2, &bindingBuff, 1, buffMngr->getLayout());
		}
		m_layout.compile();

		m_psoDescHelper.setupShaderStages(pipelineInfo);
		m_psoDescHelper.pipelineDesc.pipelineLayout = m_layout.getPipelineLayoutHandle();

		m_instanceAttribute.shaderInputSlot = AttributeSemantic(AttributeSemanticName::TEXCOORD, 0);
		m_instanceAttribute.format = ResourceFormat::RG32_UINT;
		m_instanceAttribute.perVertexOffset = 0;

		m_instanceBufferDefinition.attributes = &m_instanceAttribute;
		m_instanceBufferDefinition.numberOfVertexAttributes = 1;
		m_instanceBufferDefinition.stride = DRAW_DATA_SIZE;
		m_instanceBufferDefinition.vertexInputRate = 1;

		m_descSet = YAPT_NULL_HANDLE;
		m_pso = YAPT_NULL_HANDLE;
		m_psoRenderPassSignature = 0;

		m_buildDrawsPass.init(getRenderer(), loader->getShaderPipeline("realtimeBuildMeshletDraws"));
		m_buildDrawsPass.createPipelineState();
		m_buildDrawsConstants.init(data.pipelineLifetimeResources, "Realtime Build Draws Constants");
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		m_drawArgs.init(gfx, "Realtime Meshlet Draw Args", 0, sizeof(DrawIndirectArguments), MIN_DRAW_CAPACITY);
		m_drawInstances.init(gfx, "Realtime Meshlet Draw Data", 0, DRAW_DATA_SIZE, MIN_DRAW_CAPACITY);
	}

	void DeferredMaterialsStage::createNodes()
	{
		{
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)}
			};
			m_buildDrawsNode = getGraph()->createComputeNode(countOf(slotdefs), slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<DeferredMaterialsStage*>(usrData)->executeBuildDraws(execContext);
				},
				this, "buildMeshletDrawsNode");
		}

		RenderGraphNodeSlotDefinition slotdefs[] =
		{
			{
				RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				VisibilityFormat,
				RESOURCE_USAGE_RENDER_TARGET_TEXTURE,
				ACCESS_FLAGS_READ_WRITE,
				SHADERSTAGE_FRAGMENT,
				1,
				1,
				RenderNodeClearFrequency::ALWAYS,
				s_VisibilityClear)
			},
			{
				RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
				ResourceFormat::D24_UNORM_S8_UINT,
				RESOURCE_USAGE_DEPTH_STENCIL_TEXTURE,
				ACCESS_FLAGS_READ_WRITE,
				SHADERSTAGE_FRAGMENT,
				1,
				1,
				RenderNodeClearFrequency::ALWAYS,
				s_DepthClear)
			},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_VERTEX_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX)},
			{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX)}
		};

		m_renderNode = getGraph()->createRenderNode(countOf(slotdefs), slotdefs, []
		(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
			{
				static_cast<DeferredMaterialsStage*>(usrData)->execute(execContext);
			},
			this, "deferredMaterialsNode");

		getGraph()->createEdge(m_buildDrawsNode, BUILD_SLOT_DRAW_ARGS, m_renderNode, RENDER_SLOT_DRAW_ARGS);
		getGraph()->createEdge(m_buildDrawsNode, BUILD_SLOT_DRAW_INSTANCES, m_renderNode, RENDER_SLOT_DRAW_INSTANCES);
	}

	void DeferredMaterialsStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_drawArgs.onRenderGraphCompiled(getGraph(), m_buildDrawsNode->getRenderGraphResourceIdForSlot(BUILD_SLOT_DRAW_ARGS));
		m_drawInstances.onRenderGraphCompiled(getGraph(), m_buildDrawsNode->getRenderGraphResourceIdForSlot(BUILD_SLOT_DRAW_INSTANCES));

		m_psoDescHelper.pipelineDesc.renderPass = m_renderNode->getRenderPassHandle();

		uint64_t signature = m_renderNode->getAttachmentSignature();
		if (signature != m_psoRenderPassSignature)
		{
			destroyPso();
			m_psoRenderPassSignature = signature;
		}
	}

	void DeferredMaterialsStage::shutdown()
	{
		destroyPso();
		m_buildDrawsPass.deinit();
		m_drawArgs.release();
		m_drawInstances.release();
		if (m_descSet != YAPT_NULL_HANDLE)
		{
			m_layout.getDescriptorSetUtility(0).freeDescriptorSet(m_descSet);
			m_descSet = YAPT_NULL_HANDLE;
		}
	}

	void DeferredMaterialsStage::destroyPso()
	{
		if (m_pso != YAPT_NULL_HANDLE)
		{
			Gfx::destroyGraphicsPipelineState(getRenderer()->getGfxHandle(), m_pso);
			m_pso = YAPT_NULL_HANDLE;
		}
	}

	void DeferredMaterialsStage::recreatePso()
	{
		destroyPso();
		m_psoDescHelper.setVertexBufferDefinitions(&m_instanceBufferDefinition, 1);
		m_pso = Gfx::createGraphicsPipelineState(getRenderer()->getGfxHandle(), m_psoDescHelper.pipelineDesc);
		m_psoDescHelper.setVertexBufferDefinitions(nullptr, 0);
	}

	void DeferredMaterialsStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		{
			RenderGraphResourceId resId = m_renderNode->getRenderGraphResourceIdForSlot(0);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1, MemoryType::DEFAULT, s_VisibilityClear, true);
			m_visibilityTarget = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Deferred Materials Visibility Target");
			getGraph()->setRenderGraphResourceTexture(resId, m_visibilityTarget);
		}

		{
			RenderGraphResourceId resId = m_renderNode->getRenderGraphResourceIdForSlot(1);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc depthDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1, MemoryType::DEFAULT, s_DepthClear, true);
			m_depthTarget = data.resolutionDependantResourcesPool->requestTexture(depthDesc, "Deferred Materials Depth Target");
			getGraph()->setRenderGraphResourceTexture(resId, m_depthTarget);
		}

		if (data.resolutionChanged)
		{
			m_psoDescHelper.setDefaults((float)data.newRenderResolutionWidth, (float)data.newRenderResolutionHeight);
			m_psoDescHelper.depthStencilState.depthTestEnable = true;
			m_psoDescHelper.depthStencilState.depthWriteEnable = true;
			recreatePso();
		}
		else if (m_pso == YAPT_NULL_HANDLE)
		{
			recreatePso();
		}
	}

	JobHandle DeferredMaterialsStage::prepare(const PrepareData& data)
	{
		return {};
	}

	void DeferredMaterialsStage::setDrawCapacity(uint32_t drawCapacity)
	{
		m_drawCapacity = drawCapacity;
	}

	JobHandle DeferredMaterialsStage::update(const UpdateData& data)
	{
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		RenderGraph* graph = getGraph();
		m_drawArgs.ensureCapacity(m_drawCapacity);
		m_drawInstances.ensureCapacity(m_drawCapacity);
		{
			m_buildDrawsConstants.getData()->drawCapacity = min(m_drawArgs.getCapacity(), m_drawInstances.getCapacity());
			m_buildDrawsConstants.flush();

			size_t nodeIndex = m_buildDrawsNode->getSortedIndex();
			BufferViewHandle visibleMeshlets = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, BUILD_SLOT_VISIBLE_MESHLETS));
			BufferViewHandle records = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, BUILD_SLOT_MESHLET_RECORDS));
			BufferViewHandle drawArgs = getRawView(gfx, m_drawArgs.getBuffer());
			BufferViewHandle drawInstances = getRawView(gfx, m_drawInstances.getBuffer());
			BufferViewHandle meshlets = m_sceneResources->getMeshManager()->getMeshletBufferViewHandle();
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_buildDrawsConstants.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&visibleMeshlets)},
				{2, 0, 1, DescriptorPtr(&records)},
				{3, 0, 1, DescriptorPtr(&drawArgs)},
				{4, 0, 1, DescriptorPtr(&drawInstances)},
				{8, 0, 1, DescriptorPtr(&meshlets)}
			};
			m_buildDrawsPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			BufferViewDesc instancesDesc;
			instancesDesc.structureStrideInBytes = DRAW_DATA_SIZE;
			m_drawInstancesView = Gfx::getBufferView(gfx, m_drawInstances.getBuffer(), instancesDesc);
			m_drawCountBuffer = graph->getBufferFromNodeSlot(m_renderNode->getSortedIndex(), RENDER_SLOT_DRAW_COUNT);
		}

		DescriptorSetUtility& descSetUtility = m_layout.getDescriptorSetUtility(0);
		if (m_descSet != YAPT_NULL_HANDLE)
		{
			descSetUtility.freeDescriptorSet(m_descSet);
		}
		m_descSet = descSetUtility.getNewDescriptorSet();

		const SceneInstanceData& instanceData = m_sceneResources->getInstanceData();
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = instanceData.getTransformsBufferView();
		BufferViewHandle matMeshIndices = instanceData.getMaterialAndMeshIndicesBufferView();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();

		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&viewConstants)},
			{3, 0, 1, DescriptorPtr(&transforms)},
			{4, 0, 1, DescriptorPtr(&matMeshIndices)},
			{7, 0, 1, DescriptorPtr(&meshEntries)},
		};
		Gfx::updateDescriptorSet(getRenderer()->getGfxHandle(), m_descSet, updates, countOf(updates));
		return {};
	}

	void DeferredMaterialsStage::executeBuildDraws(const RenderGraphNodeExecutionContext& execContext)
	{
		BufferHandle args = getGraph()->getBufferFromNodeSlot(m_buildDrawsNode->getSortedIndex(), BUILD_SLOT_VISIBLE_MESHLETS_ARGS);
		m_buildDrawsPass.dispatchIndirect(execContext.cmdBuffer, args, 0);
	}

	void DeferredMaterialsStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		if (m_pso == YAPT_NULL_HANDLE) return;

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();

		Gfx::setGraphicsPipelineState(gfx, execContext.cmdBuffer, m_pso);

		DescriptorSetHandle bindings[] = {
			m_descSet,
			texMngr->getTextureArrayDescSet(),
			buffMngr->getBufferArrayDescSet()
		};
		Gfx::bindDescriptorSets(gfx, execContext.cmdBuffer, BindingPoint::BINDING_POINT_GRAPHICS, m_layout.getPipelineLayoutHandle(), bindings, 0, countOf(bindings), nullptr, 0);

		Gfx::setVertexBuffers(gfx, execContext.cmdBuffer, &m_drawInstancesView, 1, 0);

		uint32_t maxDrawCount = min(m_drawArgs.getCapacity(), m_drawInstances.getCapacity());
		Gfx::drawIndirect(gfx, execContext.cmdBuffer, m_drawArgs.getBuffer(), 0, maxDrawCount, sizeof(DrawIndirectArguments), m_drawCountBuffer, 0);
	}

	RenderStageConnection DeferredMaterialsStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn;
		switch (id)
		{
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY:
			conn.node = m_renderNode;
			conn.slot = 0;
			break;
		case DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH:
			conn.node = m_renderNode;
			conn.slot = 1;
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void DeferredMaterialsStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS:
			//the build node reads the payloads, the draw takes its count from the list header
			getGraph()->createEdge(connection.node, connection.slot, m_buildDrawsNode, BUILD_SLOT_VISIBLE_MESHLETS);
			getGraph()->createEdge(connection.node, connection.slot, m_renderNode, RENDER_SLOT_DRAW_COUNT);
			break;
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_ARGS:
			getGraph()->createEdge(connection.node, connection.slot, m_buildDrawsNode, BUILD_SLOT_VISIBLE_MESHLETS_ARGS);
			break;
		case DEFERREDMATERIALS_STAGE_CONNECTION_MESHLET_RECORDS:
			getGraph()->createEdge(connection.node, connection.slot, m_buildDrawsNode, BUILD_SLOT_MESHLET_RECORDS);
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
