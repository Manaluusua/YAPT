#include <RealtimeRenderer/MeshDebugStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Gfx/GfxApi.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/PipelineStateDescriptionUtility.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>

namespace YAPT
{
	static const ClearValue s_ColorClear = ClearValue::ClearValue(0.05f, 0.05f, 0.05f, 1.f);
	static const ClearValue s_DepthClear = depthClearValue();


	MeshDebugStage::MeshDebugStage(bool outputDirectlyToSwapchain)
		:m_outputToSwapchain(outputDirectlyToSwapchain),
		m_renderMeshesNode(nullptr),
		m_colorTarget(YAPT_NULL_HANDLE),
		m_descSet(YAPT_NULL_HANDLE),
		m_psoRenderPassSignature(0)
	{
		  
	}
	MeshDebugStage::~MeshDebugStage()
	{

	}

	void MeshDebugStage::replicateRenderVars()
	{

	}

	void MeshDebugStage::initialize(const InitializeData& data)
	{
		m_renderDataIndex = getRenderer()->getRenderObjectManager().acquireRenderDataIndex();
		assert(getRenderer()->getRenderObjectManager().isValidRenderDataIndex(m_renderDataIndex));

		ShaderLibrary* loader = getRenderer()->getShaderLibrary();
		const ShaderLibrary::ShaderPipelineInfo* dbg = loader->getShaderPipeline("meshDebug");

		m_vertexInputSemantics.assign(dbg->reflection->getInputAttributes(), dbg->reflection->getInputAttributes() + dbg->reflection->getNumberOfInputAttributes());

		m_layout.initFromShaderReflection(getRenderer()->getGfxHandle(), dbg->reflection);
		m_layout.setDynamic(0, 0);
		m_layout.compile();
		m_psoDescHelper.setDefaults();
		m_psoDescHelper.depthStencilState.depthTestEnable = true;
		m_psoDescHelper.depthStencilState.depthWriteEnable = true;
		m_psoDescHelper.setupShaderStages(dbg);
		m_psoDescHelper.pipelineDesc.pipelineLayout = m_layout.getPipelineLayoutHandle();

		m_descSet = YAPT_NULL_HANDLE;
		m_refreshAllRenderObjects = true;
		m_psoRenderPassSignature = 0;
	}

	void MeshDebugStage::createNodes()
	{
		{
			RenderGraphNodeSlotDefinition slotdefs[] =
			{
				{
					RenderGraphTextureSlotDefinition(ResourceDimension::TEXTURE_2D,
					m_outputToSwapchain ? ResourceFormat::UNKNOWN : ResourceFormat::RGBA8_SRGB,
					RESOURCE_USAGE_RENDER_TARGET_TEXTURE,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_FRAGMENT,
					1,
					1,
					RenderNodeClearFrequency::ALWAYS,
					s_ColorClear)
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
				}
			};

			m_renderMeshesNode = getGraph()->createRenderNode(2, slotdefs, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<MeshDebugStage*>(usrData)->execute(execContext);
				},
				this, "meshDebugNode");

		}
	}

	void MeshDebugStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_psoDescHelper.pipelineDesc.renderPass = m_renderMeshesNode->getRenderPassHandle();

		uint64_t signature = m_renderMeshesNode->getAttachmentSignature();
		if (signature != m_psoRenderPassSignature)
		{
			clearPSOs();
			m_refreshAllRenderObjects = true;
			m_psoRenderPassSignature = signature;
		}
	}

	void MeshDebugStage::shutdown()
	{
		clearPSOs();
		getRenderer()->getRenderObjectManager().freeRenderDataIndex(m_renderDataIndex);
		
	}

	void MeshDebugStage::clearPSOs()
	{
		for (const PSOEntry& entry : m_pipelineStateObjects)
		{
			for (GraphicsPipelineStateHandle pso : entry.psos)
			{
				Gfx::destroyGraphicsPipelineState(getRenderer()->getGfxHandle(), pso);
			}
		}
		m_pipelineStateObjects.clear();
		m_meshLayoutToPSOIndex.clear();
	}


	void MeshDebugStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{

		m_renderWidth = data.newRenderResolutionWidth;
		m_renderHeight = data.newRenderResolutionHeight;

		bool needToCreateColorTarget = !m_outputToSwapchain || (m_renderMeshesNode->getNumberOfInputEdges(0) == 0);
		bool needToCreateDepthTarget = !m_outputToSwapchain || (m_renderMeshesNode->getNumberOfInputEdges(1) == 0);

		if (needToCreateColorTarget)
		{
			//color
			
			RenderGraphResourceId renderTargetResId = m_renderMeshesNode->getRenderGraphResourceIdForSlot(0);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(renderTargetResId);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1, MemoryType::DEFAULT, s_ColorClear, true);
			m_colorTarget = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Mesh Debug Stage Color Target");
			getGraph()->setRenderGraphResourceTexture(renderTargetResId, m_colorTarget);
		}

		//depth
		if(needToCreateDepthTarget)
		{
			RenderGraphResourceId renderTargetResId = m_renderMeshesNode->getRenderGraphResourceIdForSlot(1);
			const RenderGraphResourceDescription& desc = getGraph()->getRenderGraphResourceDescription(renderTargetResId);
			TextureDesc depthDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, data.newRenderResolutionWidth, data.newRenderResolutionHeight, 1, 1, MemoryType::DEFAULT, s_DepthClear, true);

			m_depthTarget = data.resolutionDependantResourcesPool->requestTexture(depthDesc, "Mesh Debug Stage Depth Target");
			getGraph()->setRenderGraphResourceTexture(renderTargetResId, m_depthTarget);
		}


	}


	JobHandle MeshDebugStage::prepare(const PrepareData& cntx)
	{
		return {};
	}
	JobHandle MeshDebugStage::update(const UpdateData& cntx)
	{
		replicateRenderVars();
		
		
		//create descset for this frame
		if (m_descSet != YAPT_NULL_HANDLE)
		{
			m_layout.getDescriptorSetUtility(0).freeDescriptorSet(m_descSet);
		}
		m_descSet = m_layout.getDescriptorSetUtility(0).getNewDescriptorSet();

		BufferViewHandle viewHandle = getRenderer()->getCurrentRenderView().getMVPBufferView();

		if (viewHandle == YAPT_NULL_HANDLE) return {};

		DescriptorSetUpdate update;
		update.descriptor = DescriptorPtr(&viewHandle);
		update.descriptorCount = 1;
		update.dstArrayElement = 0;
		update.dstBinding = 0;

		Gfx::updateDescriptorSet(getRenderer()->getGfxHandle(), m_descSet, &update, 1);
		return {};
	}

	void MeshDebugStage::execute(const RenderGraphNodeExecutionContext& execContext)
	{
		updateRenderObjectChanges();
		sortRenderObjectsToBuckets();

		//draw
		RenderObjectManager& roMngr = getRenderer()->getRenderObjectManager();
		MeshIndex* meshIDs = roMngr.getAllMeshes();
		MeshManager& meshMngr = getRenderer()->getMeshManager();
		GfxApiHandle gfx = getRenderer()->getGfxHandle();
		std::vector<BufferViewHandle> buffers;

		DescriptorSetHandle descSetBind = m_descSet;

		size_t perObjectBufferEntrySize = getRenderer()->getCurrentRenderView().getMVPBufferPerEntrySize();

		for (size_t b = 0; b < m_renderObjectBuckets.size(); ++b)
		{
			std::vector<size_t>& drawIndices =  m_renderObjectBuckets[b];
			if (drawIndices.empty()) continue;
			const PSOEntry& psoEntry = m_pipelineStateObjects[b / WINDING_COUNT];
			Gfx::setGraphicsPipelineState(gfx, execContext.cmdBuffer, psoEntry.psos[b % WINDING_COUNT]);
			setViewportAndScissor(gfx, execContext.cmdBuffer, m_renderWidth, m_renderHeight);
			const MeshToVertexInputLayoutMappingUtility& meshMappingUtility = psoEntry.vertexBufferMapping;
			MeshIndex lastMeshID = InvalidMeshIndex;

			for (size_t i = 0; i < drawIndices.size(); ++i)
			{
				size_t drawIndex = drawIndices[i];
				MeshIndex meshID = meshIDs[drawIndex];
				MeshInternal* mesh = meshMngr.getMeshInternal(meshID);
				if (meshID != lastMeshID)
				{
					buffers.clear();
					
					for (size_t vBuffDefIndex = 0; vBuffDefIndex < meshMappingUtility.getNumberOfVertexBufferDefinitions(); ++vBuffDefIndex)
					{
						size_t vBuffIndex = meshMappingUtility.getBufferIndexForDefinitionAtIndex(vBuffDefIndex);
						buffers.push_back(mesh->getVertexBuffer(vBuffIndex).bufferView);
					}

					Gfx::setVertexBuffers(gfx, execContext.cmdBuffer, buffers.data(), buffers.size(), 0);
					Gfx::setIndexBuffer(gfx, execContext.cmdBuffer, mesh->getIndexBuffer().bufferView);
					lastMeshID = meshID;
				}
				    
				size_t dynBuffOffset = drawIndex * perObjectBufferEntrySize;
				Gfx::bindDescriptorSets(gfx, execContext.cmdBuffer,BindingPoint::BINDING_POINT_GRAPHICS, m_layout.getPipelineLayoutHandle(), &descSetBind, 0, 1, &dynBuffOffset, 1);

				for (size_t submesh = 0; submesh < mesh->getSubmeshCount(); ++submesh)
				{
					const SubmeshDefinition& smRange = mesh->getSubmesh(submesh);

					Gfx::drawIndexed(gfx, execContext.cmdBuffer, (uint32_t)smRange.indexCount, 1, (uint32_t)smRange.indexOffset, (uint32_t)smRange.vertexOffset, 0);
				}

				

			}
    
		}

	}

	void MeshDebugStage::sortRenderObjectsToBuckets()
	{
		//sort renderobjects to buckets
		m_renderObjectBuckets.resize(m_pipelineStateObjects.size() * WINDING_COUNT);
		for (size_t i = 0; i < m_renderObjectBuckets.size(); ++i)
		{
			m_renderObjectBuckets[i].clear();
		}

		RenderObjectManager& roMngr = getRenderer()->getRenderObjectManager();
		RenderObjectManager::RenderData* datas = roMngr.getAllRenderData(m_renderDataIndex);
		const mat4* worldMatrices = roMngr.getAllWorldMatrices();
		for (size_t i = 0; i < roMngr.getNumberOfObjects(); ++i)
		{
			Winding winding = glm::determinant(mat3(worldMatrices[i])) < 0.f ? WINDING_MIRRORED : WINDING_DEFAULT;
			m_renderObjectBuckets[datas[i].index * WINDING_COUNT + winding].push_back(i);

		}
	}

	void MeshDebugStage::updateRenderObjectChanges()
	{
		RenderObjectManager& roMngr = getRenderer()->getRenderObjectManager();
		MeshManager& meshMngr = getRenderer()->getMeshManager();
		if (m_refreshAllRenderObjects)
		{
			m_refreshAllRenderObjects = false;
			MeshIndex* meshes = roMngr.getAllMeshes();
			RenderObjectManager::RenderData* datas = roMngr.getAllRenderData(m_renderDataIndex);

			for (size_t i = 0; i < roMngr.getNumberOfObjects(); ++i)
			{
				MeshInternal* mesh = meshMngr.getMeshInternal(meshes[i]);
				RenderObjectManager::RenderData& data = datas[i];
				assignToPSOBucket(mesh, data);
			}
		}
		else
		{
			const RenderObjectId* ids;
			size_t count;
			roMngr.getCreatedEntries(ids, count);
			for (size_t i = 0; i < count; ++i)
			{
				assignToPSOBucket(meshMngr.getMeshInternal(roMngr.getMeshForId(ids[i])), *roMngr.getRenderDataForId(ids[i],m_renderDataIndex));
			}

			roMngr.getModifiedEntries(ids, count);
			for (size_t i = 0; i < count; ++i)
			{
				assignToPSOBucket(meshMngr.getMeshInternal(roMngr.getMeshForId(ids[i])), *roMngr.getRenderDataForId(ids[i], m_renderDataIndex));
			}
		}
		
	}

	void MeshDebugStage::assignToPSOBucket(MeshInternal* mesh, RenderObjectManager::RenderData& data)
	{
		auto iter = m_meshLayoutToPSOIndex.find(mesh->getMeshLayoutID());

		if (iter != m_meshLayoutToPSOIndex.end())
		{
			data.index = iter->second;
		}
		else
		{			
			m_pipelineStateObjects.resize(m_pipelineStateObjects.size() + 1);
			PSOEntry& psoEntry = m_pipelineStateObjects.back();
			bool mappingSuccesfull = psoEntry.vertexBufferMapping.generateMapping(mesh->getLayoutInfo(), m_vertexInputSemantics.data(), m_vertexInputSemantics.size());
			assert(mappingSuccesfull);

			m_psoDescHelper.setVertexBufferDefinitions(psoEntry.vertexBufferMapping.getVertexBufferDefinitions(), psoEntry.vertexBufferMapping.getNumberOfVertexBufferDefinitions());
			FrontFace& frontFace = m_psoDescHelper.rasterizerStateDescription.frontFace;
			const FrontFace defaultFrontFace = frontFace;
			psoEntry.psos[WINDING_DEFAULT] = Gfx::createGraphicsPipelineState(getRenderer()->getGfxHandle(), m_psoDescHelper.pipelineDesc);
			frontFace = defaultFrontFace == FrontFace::COUNTER_CLOCKWISE ? FrontFace::CLOCKWISE : FrontFace::COUNTER_CLOCKWISE;
			psoEntry.psos[WINDING_MIRRORED] = Gfx::createGraphicsPipelineState(getRenderer()->getGfxHandle(), m_psoDescHelper.pipelineDesc);
			frontFace = defaultFrontFace;
			m_psoDescHelper.setVertexBufferDefinitions(nullptr, 0);

			m_meshLayoutToPSOIndex[mesh->getMeshLayoutID()] = m_pipelineStateObjects.size() - 1;
			

		}
		
	}

	RenderStageConnection MeshDebugStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn;
		switch (id)
		{
		case MESHDEBUG_STAGE_CONNECTION_COLOR:
		{
			conn.node = m_renderMeshesNode;
			conn.slot = 0;
			break;
		}

		case MESHDEBUG_STAGE_CONNECTION_DEPTH:
			conn.node = m_renderMeshesNode;
			conn.slot = 1;
			break;

		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}
	void MeshDebugStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		switch (id)
		{
		case MESHDEBUG_STAGE_CONNECTION_COLOR:
		{
			getGraph()->createEdge(connection.node, connection.slot, m_renderMeshesNode, 0);
			break;
		}
		case MESHDEBUG_STAGE_CONNECTION_DEPTH:
			getGraph()->createEdge(connection.node, connection.slot, m_renderMeshesNode, 1);
			break;

		default:
			assert(false && "Stage connection id not recognized");
		}
	}

}