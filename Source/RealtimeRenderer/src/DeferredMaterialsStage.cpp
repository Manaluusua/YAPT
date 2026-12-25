#include <RealtimeRenderer/DeferredMaterialsStage.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>
#include <cullingTypes.h>
#include <stdio.h>

namespace YAPT
{
	static const ClearValue s_VisibilityClear = ClearValue(0.f, 0.f, 0.f, 0.f);
	static const ClearValue s_DepthClear = depthClearValue();

	namespace
	{
		enum BuildDrawsSlots
		{
			BUILD_SLOT_VISIBLE_MESHLETS,
			BUILD_SLOT_VISIBLE_MESHLETS_ARGS,
			BUILD_SLOT_MESHLET_RECORDS,
			BUILD_SLOT_DRAW_ARGS
		};

		enum RenderSlots
		{
			RENDER_SLOT_VISIBILITY,
			RENDER_SLOT_DEPTH,
			RENDER_SLOT_DRAW_ARGS,
			RENDER_SLOT_DRAW_COUNT
		};

		const uint32_t MIN_DRAW_CAPACITY = 1024;

		BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
		{
			BufferViewDesc desc;
			desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
			return Gfx::getBufferView(gfx, buffer, desc);
		}
	}

	DeferredMaterialsStage::DeferredMaterialsStage(RealtimeSceneResources* sceneResources)
		:m_sceneResources(sceneResources),
		m_drawCapacity(0),
		m_visibilityTarget(YAPT_NULL_HANDLE),
		m_depthTarget(YAPT_NULL_HANDLE),
		m_activeVariant(SHADER_VARIANT_DEFAULT)
	{

	}

	DeferredMaterialsStage::~DeferredMaterialsStage()
	{

	}

	void DeferredMaterialsStage::initialize(const InitializeData& data)
	{
		ShaderLibrary* loader = getRenderer()->getShaderLibrary();
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();
		const DescriptorSetLayoutBinding& bindingTex = texMngr->getBindingDefinition();
		const DescriptorSetLayoutBinding& bindingBuff = buffMngr->getBindingDefinition();
		const char* const pipelineNames[SHADER_VARIANT_COUNT] = { "realtimeDeferredMaterials", "realtimeDeferredMaterialsCullPhase" };
		for (size_t v = 0; v < SHADER_VARIANT_COUNT; ++v)
		{
			Variant& variant = m_variants[v];
			const ShaderLibrary::ShaderPipelineInfo* pipelineInfo = loader->getShaderPipeline(pipelineNames[v]);
			variant.layout.initFromShaderReflection(getRenderer()->getGfxHandle(), pipelineInfo->reflection);
			variant.layout.setExplicitDescriptorSetLayout(1, &bindingTex, 1, texMngr->getLayout());
			variant.layout.setExplicitDescriptorSetLayout(2, &bindingBuff, 1, buffMngr->getLayout());
			variant.layout.compile();

			variant.psoDescHelper.setDefaults();
			variant.psoDescHelper.depthStencilState.depthTestEnable = true;
			variant.psoDescHelper.depthStencilState.depthWriteEnable = true;
			variant.psoDescHelper.setupShaderStages(pipelineInfo);
			variant.psoDescHelper.pipelineDesc.pipelineLayout = variant.layout.getPipelineLayoutHandle();
			for (size_t i = 0; i < PhaseCount; ++i)
			{
				variant.psos[i] = YAPT_NULL_HANDLE;
				variant.descSets[i] = YAPT_NULL_HANDLE;
			}
		}
		m_activeVariant = SHADER_VARIANT_DEFAULT;
		m_renderWidth = 0;
		m_renderHeight = 0;

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		for (size_t i = 0; i < PhaseCount; ++i)
		{
			Phase& phase = m_phases[i];
			char name[64];
			phase.buildDrawsPass.init(getRenderer(), loader->getShaderPipeline("realtimeBuildMeshletDraws"));
			phase.buildDrawsPass.createPipelineState();
			snprintf(name, sizeof(name), "Realtime Build Draws Constants Phase %zu", i + 1);
			phase.buildDrawsConstants.init(data.pipelineLifetimeResources, name);
			snprintf(name, sizeof(name), "Realtime Meshlet Draw Args Phase %zu", i + 1);
			phase.drawArgs.init(gfx, name, 0, sizeof(DrawIndirectArguments), MIN_DRAW_CAPACITY);
			snprintf(name, sizeof(name), "Realtime Draw Phase Constants Phase %zu", i + 1);
			phase.drawPhaseConstants.init(data.pipelineLifetimeResources, name);
			phase.drawPhaseConstants.getData()->phase = (uint32_t)i + 1;
			phase.drawPhaseConstants.flush();
			phase.psoRenderPassSignature = 0;
		}
	}

	void DeferredMaterialsStage::createNodes()
	{
		RenderGraph* graph = getGraph();
		const RenderGraphNodeExecutionCallback buildDrawsCallbacks[PhaseCount] =
		{
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<DeferredMaterialsStage*>(usrData)->executeBuildDraws(0, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<DeferredMaterialsStage*>(usrData)->executeBuildDraws(1, execContext); }
		};
		const RenderGraphNodeExecutionCallback drawCallbacks[PhaseCount] =
		{
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<DeferredMaterialsStage*>(usrData)->execute(0, execContext); },
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<DeferredMaterialsStage*>(usrData)->execute(1, execContext); }
		};
		for (size_t i = 0; i < PhaseCount; ++i)
		{
			Phase& phase = m_phases[i];
			{
				RenderGraphNodeSlotDefinition slotdefs[] =
				{
					{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
					{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
					{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE)},
					{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_WRITE, SHADERSTAGE_COMPUTE)}
				};
				phase.buildDrawsNode = graph->createComputeNode(countOf(slotdefs), slotdefs, buildDrawsCallbacks[i], this, i == 0 ? "buildMeshletDrawsPhase1Node" : "buildMeshletDrawsPhase2Node");
			}

			//phase 1 clears, phase 2 adds to what phase 1 drew
			RenderNodeClearFrequency clear = i == 0 ? RenderNodeClearFrequency::ALWAYS : RenderNodeClearFrequency::NONE;
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, VisibilityFormat, RESOURCE_USAGE_RENDER_TARGET_TEXTURE,
					ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_FRAGMENT, 1, 1, clear, s_VisibilityClear)},
				{RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D, ResourceFormat::D32_SFLOAT, RESOURCE_USAGE_DEPTH_STENCIL_TEXTURE,
					ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_FRAGMENT, 1, 1, clear, s_DepthClear)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX)},
				{RenderGraphBufferSlotDefinition(RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_VERTEX)}
			};
			phase.renderNode = graph->createRenderNode(countOf(slotdefs), slotdefs, drawCallbacks[i], this, i == 0 ? "deferredMaterialsPhase1Node" : "deferredMaterialsPhase2Node");

			graph->createEdge(phase.buildDrawsNode, BUILD_SLOT_DRAW_ARGS, phase.renderNode, RENDER_SLOT_DRAW_ARGS);
		}

		graph->createEdge(m_phases[0].renderNode, RENDER_SLOT_VISIBILITY, m_phases[1].renderNode, RENDER_SLOT_VISIBILITY);
		graph->createEdge(m_phases[0].renderNode, RENDER_SLOT_DEPTH, m_phases[1].renderNode, RENDER_SLOT_DEPTH);
	}

	void DeferredMaterialsStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		bool renderPassesChanged = false;
		for (Phase& phase : m_phases)
		{
			phase.drawArgs.onRenderGraphCompiled(getGraph(), phase.buildDrawsNode->getRenderGraphResourceIdForSlot(BUILD_SLOT_DRAW_ARGS));

			uint64_t signature = phase.renderNode->getAttachmentSignature();
			renderPassesChanged = renderPassesChanged || signature != phase.psoRenderPassSignature;
			phase.psoRenderPassSignature = signature;
		}
		if (renderPassesChanged)
		{
			destroyPsos();
		}
	}

	void DeferredMaterialsStage::shutdown()
	{
		destroyPsos();
		for (Phase& phase : m_phases)
		{
			phase.buildDrawsPass.deinit();
			phase.drawArgs.release();
		}
		for (Variant& variant : m_variants)
		{
			for (DescriptorSetHandle& descSet : variant.descSets)
			{
				if (descSet != YAPT_NULL_HANDLE)
				{
					variant.layout.getDescriptorSetUtility(0).freeDescriptorSet(descSet);
					descSet = YAPT_NULL_HANDLE;
				}
			}
		}
	}

	void DeferredMaterialsStage::destroyPsos()
	{
		for (Variant& variant : m_variants)
		{
			for (GraphicsPipelineStateHandle& pso : variant.psos)
			{
				if (pso != YAPT_NULL_HANDLE)
				{
					Gfx::destroyGraphicsPipelineState(getRenderer()->getGfxHandle(), pso);
					pso = YAPT_NULL_HANDLE;
				}
			}
		}
	}

	bool DeferredMaterialsStage::havePsos() const
	{
		for (const Variant& variant : m_variants)
		{
			for (GraphicsPipelineStateHandle pso : variant.psos)
			{
				if (pso == YAPT_NULL_HANDLE)
				{
					return false;
				}
			}
		}
		return true;
	}

	//the phases' render passes differ in their load operations, each gets its own pso per shader variant
	void DeferredMaterialsStage::recreatePsos()
	{
		destroyPsos();
		for (Variant& variant : m_variants)
		{
			for (size_t i = 0; i < PhaseCount; ++i)
			{
				variant.psoDescHelper.pipelineDesc.renderPass = m_phases[i].renderNode->getRenderPassHandle();
				variant.psos[i] = Gfx::createGraphicsPipelineState(getRenderer()->getGfxHandle(), variant.psoDescHelper.pipelineDesc);
			}
		}
	}

	void DeferredMaterialsStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{
		RenderNode* owner = m_phases[0].renderNode;
		{
			RenderGraphResourceId resId = owner->getRenderGraphResourceIdForSlot(RENDER_SLOT_VISIBILITY);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1, MemoryType::DEFAULT, s_VisibilityClear, true);
			m_visibilityTarget = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Deferred Materials Visibility Target");
			getGraph()->setRenderGraphResourceTexture(resId, m_visibilityTarget);
		}

		{
			RenderGraphResourceId resId = owner->getRenderGraphResourceIdForSlot(RENDER_SLOT_DEPTH);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(resId);
			TextureDesc depthDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1, MemoryType::DEFAULT, s_DepthClear, true);
			m_depthTarget = data.resolutionDependantResourcesPool->requestTexture(depthDesc, "Deferred Materials Depth Target");
			getGraph()->setRenderGraphResourceTexture(resId, m_depthTarget);
		}

		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;
		if (!havePsos())
		{
			recreatePsos();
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
		BufferViewHandle meshlets = m_sceneResources->getMeshManager()->getMeshletBufferViewHandle();
		for (size_t i = 0; i < PhaseCount; ++i)
		{
			Phase& phase = m_phases[i];
			phase.drawArgs.ensureCapacity(m_drawCapacity);
			phase.buildDrawsConstants.getData()->drawCapacity = phase.drawArgs.getCapacity();
			phase.buildDrawsConstants.flush();

			size_t nodeIndex = phase.buildDrawsNode->getSortedIndex();
			BufferViewHandle visibleMeshlets = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, BUILD_SLOT_VISIBLE_MESHLETS));
			BufferViewHandle records = getRawView(gfx, graph->getBufferFromNodeSlot(nodeIndex, BUILD_SLOT_MESHLET_RECORDS));
			BufferViewHandle drawArgs = getRawView(gfx, phase.drawArgs.getBuffer());
			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(phase.buildDrawsConstants.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&visibleMeshlets)},
				{2, 0, 1, DescriptorPtr(&records)},
				{3, 0, 1, DescriptorPtr(&drawArgs)},
				{8, 0, 1, DescriptorPtr(&meshlets)}
			};
			phase.buildDrawsPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
			phase.drawCountBuffer = graph->getBufferFromNodeSlot(phase.renderNode->getSortedIndex(), RENDER_SLOT_DRAW_COUNT);
		}

		//the debug variant (and its phase constants) only while its view is shown, the default one has nothing extra
		m_activeVariant = m_sceneResources->getDebugView() == REALTIME_DEBUG_VIEW_OPTION_CULL_PHASE ? SHADER_VARIANT_CULL_PHASE : SHADER_VARIANT_DEFAULT;
		Variant& variant = m_variants[m_activeVariant];
		DescriptorSetUtility& descSetUtility = variant.layout.getDescriptorSetUtility(0);

		const SceneInstanceData& instanceData = m_sceneResources->getInstanceData();
		BufferViewHandle viewConstants = m_sceneResources->getViewConstantsView();
		BufferViewHandle transforms = instanceData.getTransformsBufferView();
		BufferViewHandle matMeshIndices = instanceData.getMaterialAndMeshIndicesBufferView();
		BufferViewHandle meshEntries = m_sceneResources->getMeshManager()->getBufferViewHandle();

		for (size_t i = 0; i < PhaseCount; ++i)
		{
			DescriptorSetHandle& descSet = variant.descSets[i];
			if (descSet != YAPT_NULL_HANDLE)
			{
				descSetUtility.freeDescriptorSet(descSet);
			}
			descSet = descSetUtility.getNewDescriptorSet();

			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(&viewConstants)},
				{3, 0, 1, DescriptorPtr(&transforms)},
				{4, 0, 1, DescriptorPtr(&matMeshIndices)},
				{7, 0, 1, DescriptorPtr(&meshEntries)},
				{1, 0, 1, DescriptorPtr(m_phases[i].drawPhaseConstants.getViewPtr())}
			};
			Gfx::updateDescriptorSet(gfx, descSet, updates, m_activeVariant == SHADER_VARIANT_CULL_PHASE ? countOf(updates) : countOf(updates) - 1);
		}
		return {};
	}

	void DeferredMaterialsStage::executeBuildDraws(size_t phaseIndex, const RenderGraphNodeExecutionContext& execContext)
	{
		Phase& phase = m_phases[phaseIndex];
		BufferHandle args = getGraph()->getBufferFromNodeSlot(phase.buildDrawsNode->getSortedIndex(), BUILD_SLOT_VISIBLE_MESHLETS_ARGS);
		phase.buildDrawsPass.dispatchIndirect(execContext.cmdBuffer, args, 0);
	}

	void DeferredMaterialsStage::execute(size_t phaseIndex, const RenderGraphNodeExecutionContext& execContext)
	{
		Phase& phase = m_phases[phaseIndex];
		Variant& variant = m_variants[m_activeVariant];
		GraphicsPipelineStateHandle pso = variant.psos[phaseIndex];
		if (pso == YAPT_NULL_HANDLE) return;

		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		BindlessTextureManager* texMngr = getRenderer()->getTextureManager();
		BindlessBufferManager* buffMngr = getRenderer()->getBufferManager();

		Gfx::setGraphicsPipelineState(gfx, execContext.cmdBuffer, pso);
		setViewportAndScissor(gfx, execContext.cmdBuffer, m_renderWidth, m_renderHeight);

		DescriptorSetHandle bindings[] = {
			variant.descSets[phaseIndex],
			texMngr->getTextureArrayDescSet(),
			buffMngr->getBufferArrayDescSet()
		};
		Gfx::bindDescriptorSets(gfx, execContext.cmdBuffer, BindingPoint::BINDING_POINT_GRAPHICS, variant.layout.getPipelineLayoutHandle(), bindings, 0, countOf(bindings), nullptr, 0);

		Gfx::drawIndirect(gfx, execContext.cmdBuffer, phase.drawArgs.getBuffer(), 0, phase.drawArgs.getCapacity(), sizeof(DrawIndirectArguments), phase.drawCountBuffer, 0);
	}

	RenderStageConnection DeferredMaterialsStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn = {};
		switch (id)
		{
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBILITY:
			conn = { m_phases[1].renderNode, RENDER_SLOT_VISIBILITY };
			break;
		case DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH:
			conn = { m_phases[1].renderNode, RENDER_SLOT_DEPTH };
			break;
		case DEFERREDMATERIALS_STAGE_CONNECTION_DEPTH_PHASE1:
			conn = { m_phases[0].renderNode, RENDER_SLOT_DEPTH };
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}

	void DeferredMaterialsStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		RenderGraph* graph = getGraph();
		switch (id)
		{
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS:
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_PHASE2:
		{
			//the build node reads the payloads, the draw takes its count from the list header
			Phase& phase = m_phases[id == DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS ? 0 : 1];
			graph->createEdge(connection.node, connection.slot, phase.buildDrawsNode, BUILD_SLOT_VISIBLE_MESHLETS);
			graph->createEdge(connection.node, connection.slot, phase.renderNode, RENDER_SLOT_DRAW_COUNT);
			break;
		}
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_ARGS:
		case DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_PHASE2_ARGS:
		{
			Phase& phase = m_phases[id == DEFERREDMATERIALS_STAGE_CONNECTION_VISIBLE_MESHLETS_ARGS ? 0 : 1];
			graph->createEdge(connection.node, connection.slot, phase.buildDrawsNode, BUILD_SLOT_VISIBLE_MESHLETS_ARGS);
			break;
		}
		case DEFERREDMATERIALS_STAGE_CONNECTION_MESHLET_RECORDS:
			for (Phase& phase : m_phases)
			{
				graph->createEdge(connection.node, connection.slot, phase.buildDrawsNode, BUILD_SLOT_MESHLET_RECORDS);
			}
			break;
		default:
			assert(false && "Stage connection id not recognized");
		}
	}
}
