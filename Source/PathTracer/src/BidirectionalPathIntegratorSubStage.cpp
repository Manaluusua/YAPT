#include <PathTracer/BidirectionalPathIntegratorSubStage.h>
#include <PathTracer/PathTracerVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>

#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Math/RandUtility.h>
#include <Math/MathUtility.h>
#include <Gfx/GfxBasicTypesUtility.h>
#include <Renderer/Shared/TextureImpl.h>
#include <Renderer/Shared/BufferImpl.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/LightManager.h>
#include <cstdlib>

#define MAX_LIGHT_PATH_VERTICES_HARD_LIMIT 16u //keep in sync with shader

namespace YAPT
{
	constexpr glm::uvec3 WG_SIZE_CAM_STAGE = glm::uvec3(8, 8, 1);
	constexpr glm::uvec3 WG_SIZE_LIGHT_STAGE = glm::uvec3(64, 1, 1);
	constexpr uint32_t MAX_VERTICES_PER_LIGHT_PATH = MAX_LIGHT_PATH_VERTICES_HARD_LIMIT;
	constexpr float ACTUAL_ALLOCATED_VERTICES_PER_PATH_RATIO = 0.8f;
	constexpr glm::uvec2 TEXELS_PER_LIGHTPATH = glm::uvec2(8, 8);

	BidirectionalPathIntegratorSubStage::BidirectionalPathIntegratorSubStage()
		:m_constantsGPU(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_UNIFORM_BUFFER),
		m_lightPathHeadersGPU(RESOURCE_USAGE_STORAGE_BUFFER, true, false),
		m_lightPathsGPU{ RESOURCE_USAGE_STORAGE_BUFFER, RESOURCE_USAGE_STORAGE_BUFFER },
		m_countersGPU(RESOURCE_USAGE_STORAGE_BUFFER, true),
		m_pureLightPathHeadersGPU(RESOURCE_USAGE_STORAGE_BUFFER, true, false),
		m_pureLightPathNodesGPU(RESOURCE_USAGE_STORAGE_BUFFER, true, false),
		m_maxVerticesPerLightPath(MAX_VERTICES_PER_LIGHT_PATH),
		m_pixelsPerLightPath(TEXELS_PER_LIGHTPATH),
		m_texelRemapTexture(YAPT_NULL_HANDLE)

	{

	}
	BidirectionalPathIntegratorSubStage::~BidirectionalPathIntegratorSubStage()
	{

	}

	void BidirectionalPathIntegratorSubStage::initialize(AccelerationStructureProvider* accStructProvider, CRenderer* rend, RenderGraph* graph, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr, const RenderStage::InitializeData& data)
	{
		m_graph = graph;
		m_renderer = rend;
		m_accStructProvider = accStructProvider;
		m_lightPathNodesVar = m_renderer->getConcreteRendererConfiguration().getIntVariable(RVARNAME_DEBUG_BDPT_LIGHTPATHNODES);
		m_cameraPathNodesVar = m_renderer->getConcreteRendererConfiguration().getIntVariable(RVARNAME_DEBUG_BDPT_CAMERAPATHNODES);
		m_materialMngr = matMngr;
		m_meshMngr = meshMngr;

		ShaderLibrary* loader = m_renderer->getShaderLibrary();

		BindlessTextureManager* texMngr = m_renderer->getTextureManager();
		BindlessBufferManager* buffMngr = m_renderer->getBufferManager();
		const DescriptorSetLayoutBinding& bindingTex = texMngr->getBindingDefinition();
		const DescriptorSetLayoutBinding& bindingBuff = buffMngr->getBindingDefinition();

		SamplerHandle samplerHandleLinRep = m_renderer->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_REPEAT);
		SamplerHandle samplerHandleNearestRep = m_renderer->getCoreResources()->getDefaultSampler(DefaultSamplerType::NEAREST_REPEAT);
		SamplerHandle samplerHandleLinClamp = m_renderer->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_CLAMP);

		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{
				1,
				&bindingTex,
				1,
				texMngr->getLayout()
			},
			{
				2,
				&bindingBuff,
				1,
				buffMngr->getLayout()
			}
		};


		StaticSamplerEntry staticSamplers[] =
		{
			{
				"g_colorSampler",
				samplerHandleLinRep
			},
			{
				"g_pointSampler",
				samplerHandleNearestRep
			},
			{
				"g_lutSampler",
				samplerHandleLinClamp
			},
		};

		{
			const ShaderLibrary::ShaderPipelineInfo* shd = loader->getShaderPipeline("resetCountersBDPT");
			m_resetCountersNodeUtility.init(m_renderer, shd, nullptr, 0, nullptr, 0);
			m_resetCountersNodeUtility.createPipelineState();
			
		}
		
		{
			const ShaderLibrary::ShaderPipelineInfo* lightRays = loader->getShaderPipeline("lightRaysBDPT");
			m_lightPathHelperUtility.init(m_renderer, lightRays,staticSamplers, countOf(staticSamplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
			m_lightPathHelperUtility.createPipelineState();
		}

		{
			const ShaderLibrary::ShaderPipelineInfo* sortLightPaths = loader->getShaderPipeline("sortLightVertices");
			m_lightPathSortHelperUtility.init(m_renderer, sortLightPaths, nullptr);
			m_lightPathSortHelperUtility.createPipelineState();
			
		}

		{
			const ShaderLibrary::ShaderPipelineInfo* cameraRays = loader->getShaderPipeline("cameraRaysBDPT");
			m_cameraPathHelperUtility.init(m_renderer, cameraRays, staticSamplers, countOf(staticSamplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
			m_cameraPathHelperUtility.createPipelineState();
		}

		{
			const ShaderLibrary::ShaderPipelineInfo* pureLightPath0 = loader->getShaderPipeline("initializePureLightPathsBDPT");
			m_initPureLightPathsUtility.init(m_renderer, pureLightPath0, nullptr);
			m_initPureLightPathsUtility.createPipelineState();
		}

		{
			const ShaderLibrary::ShaderPipelineInfo* pureLightPath1 = loader->getShaderPipeline("calculatePureLightPathsBDPT");
			m_calculatePureLightPathsUtility.init(m_renderer, pureLightPath1, staticSamplers, countOf(staticSamplers), explicitDescSetDefs, countOf(explicitDescSetDefs));
			m_calculatePureLightPathsUtility.createPipelineState();
		}

		{
			const ShaderLibrary::ShaderPipelineInfo* pureLightPath2 = loader->getShaderPipeline("accumulatePureLightPathsBDPT");
			m_accumulatePathHelperUtility.init(m_renderer, pureLightPath2, nullptr);
			m_accumulatePathHelperUtility.createPipelineState();
		}

		m_constantsGPU.init(data.pipelineLifetimeResources);

		m_lightPathHeadersGPU.init(m_renderer->getGfxHandle());
		for (size_t i = 0; i < 2; ++i)
		{
			m_lightPathsGPU[i].init(m_renderer->getGfxHandle());
		}
		m_countersGPU.init(data.pipelineLifetimeResources, "LightPathCountersBuffer");

		m_pureLightPathHeadersGPU.init(m_renderer->getGfxHandle());
		m_pureLightPathNodesGPU.init(m_renderer->getGfxHandle());

		m_environmentImportance.initialize(m_renderer, m_graph);
		m_raytraceCommon.initialize(m_renderer, data.pipelineLifetimeResources, m_materialMngr, m_meshMngr, &m_environmentImportance);
	}

	void BidirectionalPathIntegratorSubStage::createNodes()
	{
		m_environmentImportance.createNodes();

		//RESET COUNTERS
		{
			RenderGraphNodeSlotDefinition slotdefsResetCounters[] =
			{
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_WRITE,
					SHADERSTAGE_COMPUTE)
				},
			};
			m_resetCountersNode = m_graph->createComputeNode(1, slotdefsResetCounters, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<BidirectionalPathIntegratorSubStage*>(usrData)->executeResetCounters(execContext);
				},
				this, "InitCountersNode");
		}

		//GENERATE LIGHT PATHS
		{
			RenderGraphNodeSlotDefinition slotdefsLightPaths[] =
			{
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				EnvironmentImportanceMap::getReaderSlotDefinition(SHADERSTAGE_COMPUTE)
			};
			m_lightPathsNode = m_graph->createComputeNode(countOf(slotdefsLightPaths), slotdefsLightPaths, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<BidirectionalPathIntegratorSubStage*>(usrData)->executeLightPathPass(execContext);
				},
				this, "LightPathsNode");
		}

		//SORT LIGHT PATHS
		{
			RenderGraphNodeSlotDefinition slotdefsSortLightPaths[] =
			{
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_WRITE,
					SHADERSTAGE_COMPUTE)
				},
			};

			m_lightPathsSortNode = m_graph->createComputeNode(countOf(slotdefsSortLightPaths), slotdefsSortLightPaths, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<BidirectionalPathIntegratorSubStage*>(usrData)->executeLightPathSortPass(execContext);
				},
				this, "LightPathsSortNode");
		}

		//GENERATE CAMERA PATHS & CONNECT
		{
			RenderGraphNodeSlotDefinition slotdefsCameraRaysNode[] =
			{
				{
					ResourceDimension::TEXTURE_2D,
					PathIntegratorSubStage::SampleImageFormat,
					RESOURCE_USAGE_STORAGE_TEXTURE,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE,
					1,
					1
				},
				{
					ResourceDimension::TEXTURE_2D,
					ResourceFormat::RGBA32_UINT,
					RESOURCE_USAGE_STORAGE_TEXTURE,
					ACCESS_FLAGS_WRITE,
					SHADERSTAGE_COMPUTE,
					1,
					1
				},
				{
					ResourceDimension::TEXTURE_2D,
					ResourceFormat::RGBA32_UINT,
					RESOURCE_USAGE_STORAGE_TEXTURE,
					ACCESS_FLAGS_WRITE,
					SHADERSTAGE_COMPUTE,
					1,
					1
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ,
					SHADERSTAGE_COMPUTE)
				},
				EnvironmentImportanceMap::getReaderSlotDefinition(SHADERSTAGE_COMPUTE)
			};
			m_cameraPathsNode = m_graph->createComputeNode(countOf(slotdefsCameraRaysNode), slotdefsCameraRaysNode, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<BidirectionalPathIntegratorSubStage*>(usrData)->executeCameraPathPass(execContext);
				},
				this, "CameraPathsNode");
		}

		//"PURE" LIGHT PATHS, RESET RESOURCES
		{
			RenderGraphNodeSlotDefinition slotdefsPreparePureLightPaths[] =
			{
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_WRITE,
					SHADERSTAGE_COMPUTE)
				}
			};

			m_initPureLightPathResourcesNode = m_graph->createComputeNode(countOf(slotdefsPreparePureLightPaths), slotdefsPreparePureLightPaths, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<BidirectionalPathIntegratorSubStage*>(usrData)->executePreparePureLightPathResources(execContext);
				},
				this, "InitPureLightPathResources");
		}

		//"PURE" LIGHT PATHS CALCULATE
		{
			RenderGraphNodeSlotDefinition slotdefsCalculatePureLightPaths[] =
			{
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ,
					SHADERSTAGE_COMPUTE)
				},
				EnvironmentImportanceMap::getReaderSlotDefinition(SHADERSTAGE_COMPUTE)
			};

			m_calculatePureLightPathResourcesNode = m_graph->createComputeNode(countOf(slotdefsCalculatePureLightPaths), slotdefsCalculatePureLightPaths, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<BidirectionalPathIntegratorSubStage*>(usrData)->executeCalculatePureLightPaths(execContext);
				},
				this, "CalculatePureLightPathResources");
		}
		
		//"PURE" LIGHT PATHS ACCUMULATE
		{
			RenderGraphNodeSlotDefinition slotdefsAccumulatePureLightPaths[] =
			{
				{
					ResourceDimension::TEXTURE_2D,
					PathIntegratorSubStage::SampleImageFormat,
					RESOURCE_USAGE_STORAGE_TEXTURE,
					ACCESS_FLAGS_READ_WRITE,
					SHADERSTAGE_COMPUTE,
					1,
					1
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ,
					SHADERSTAGE_COMPUTE)
				},
				{
					RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER,
					ACCESS_FLAGS_READ,
					SHADERSTAGE_COMPUTE)
				},
			};
			m_accumulatePureLightPathResourcesNode = m_graph->createComputeNode(countOf(slotdefsAccumulatePureLightPaths), slotdefsAccumulatePureLightPaths, []
			(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
				{
					static_cast<BidirectionalPathIntegratorSubStage*>(usrData)->executeAccumulatePureLightPaths(execContext);
				},
				this, "AccumulatePureLightPathResources");
		}
		


		m_environmentImportance.connectReader(m_lightPathsNode, 3);
		m_environmentImportance.connectReader(m_cameraPathsNode, 6);
		m_environmentImportance.connectReader(m_calculatePureLightPathResourcesNode, 5);

		m_graph->createEdge(m_resetCountersNode, 0, m_lightPathsNode, 2); //counters

		m_graph->createEdge(m_initPureLightPathResourcesNode, 0, m_calculatePureLightPathResourcesNode, 0); //pure light path headers
		
		m_graph->createEdge(m_lightPathsNode, 0, m_lightPathsSortNode, 0); //light node headers
		m_graph->createEdge(m_lightPathsNode, 1, m_lightPathsSortNode, 1); //light nodes, unsorted
		m_graph->createEdge(m_lightPathsNode, 2, m_lightPathsSortNode, 2); //counters

		m_graph->createEdge(m_lightPathsSortNode, 0, m_cameraPathsNode, 3); //light path headers
		m_graph->createEdge(m_lightPathsSortNode, 3, m_cameraPathsNode, 4); //light nodes, sorted
		m_graph->createEdge(m_lightPathsSortNode, 2, m_cameraPathsNode, 5); //counters

		m_graph->createEdge(m_cameraPathsNode, 5, m_calculatePureLightPathResourcesNode, 1); // counters
		m_graph->createEdge(m_cameraPathsNode, 3, m_calculatePureLightPathResourcesNode, 3); //light path headers
		m_graph->createEdge(m_cameraPathsNode, 4, m_calculatePureLightPathResourcesNode, 4); //light path nodes, sorted

		m_graph->createEdge(m_cameraPathsNode, 0, m_accumulatePureLightPathResourcesNode, 0); //sample target tex
		m_graph->createEdge(m_calculatePureLightPathResourcesNode, 0, m_accumulatePureLightPathResourcesNode, 1); //pure light path headers
		m_graph->createEdge(m_calculatePureLightPathResourcesNode, 2, m_accumulatePureLightPathResourcesNode, 2); //pure light path nodes
	}

	void BidirectionalPathIntegratorSubStage::shutdown()
	{
		m_raytraceCommon.shutdown();
		m_environmentImportance.shutdown();
		m_resetCountersNodeUtility.deinit();
		m_cameraPathHelperUtility.deinit();
		m_lightPathHelperUtility.deinit();
		m_lightPathSortHelperUtility.deinit();

		m_initPureLightPathsUtility.deinit();
		m_calculatePureLightPathsUtility.deinit();
		m_accumulatePathHelperUtility.deinit();

		m_lightPathHeadersGPU.free();
		m_pureLightPathHeadersGPU.free();
		m_pureLightPathNodesGPU.free();

		

		for (size_t i = 0; i < 2; ++i)
		{
			m_lightPathsGPU[i].free();
		}
		

	}
	void BidirectionalPathIntegratorSubStage::onRenderGraphCompiled(const RenderStage::RenderGraphLifetimeData& data)
	{

	}

	void BidirectionalPathIntegratorSubStage::onRenderResolutionChanged(const RenderStage::RenderResolutionDependantResourcesData& data, uvec2 newResolution)
	{
		m_renderResolution = newResolution;
		m_environmentImportance.onRenderResolutionChanged(data);

		{
			RenderGraphResourceId rtTarget = m_cameraPathsNode->getRenderGraphResourceIdForSlot(0);
			const RenderGraphResourceDescription& desc = m_graph->getRenderGraphResourceDescription(rtTarget);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, newResolution.x, newResolution.y, 1, 1);
			TextureHandle rtTargetTex = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Main scene RT Color Target");
			m_graph->setRenderGraphResourceTexture(rtTarget, rtTargetTex);
		}

		//Denoise output0
		{
			RenderGraphResourceId res = m_cameraPathsNode->getRenderGraphResourceIdForSlot(1);
			const RenderGraphResourceDescription& desc = m_graph->getRenderGraphResourceDescription(res);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, newResolution.x, newResolution.y, 1, 1);
			TextureHandle rtTargetTex = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Denoise Target 0");
			m_graph->setRenderGraphResourceTexture(res, rtTargetTex);
		}
		//Denoise output1
		{
			RenderGraphResourceId res = m_cameraPathsNode->getRenderGraphResourceIdForSlot(2);
			const RenderGraphResourceDescription& desc = m_graph->getRenderGraphResourceDescription(res);
			TextureDesc textureDesc(desc.resourceDimensions, desc.resourceFormat, desc.resourceUsage, newResolution.x, newResolution.y, 1, 1);
			TextureHandle rtTargetTex = data.resolutionDependantResourcesPool->requestTexture(textureDesc, "Denoise Target 1");
			m_graph->setRenderGraphResourceTexture(res, rtTargetTex);
		}
		
		//remapping of camera path pixels
		{
			recreateTexelCoordinatePermutationTexture(data);
		}

		//dummy for now
		{
			RenderGraphResourceId lightPathHeadersId = m_lightPathsNode->getRenderGraphResourceIdForSlot(0);
			RenderGraphResourceId lightPathsNodesId0 = m_lightPathsSortNode->getRenderGraphResourceIdForSlot(1);
			RenderGraphResourceId lightPathsNodesId1 = m_lightPathsSortNode->getRenderGraphResourceIdForSlot(3);
			RenderGraphResourceId countersBufferId = m_lightPathsNode->getRenderGraphResourceIdForSlot(2);

			RenderGraphResourceId pureLightPathHeadersId = m_calculatePureLightPathResourcesNode->getRenderGraphResourceIdForSlot(0);
			RenderGraphResourceId pureLightPathNodesId = m_calculatePureLightPathResourcesNode->getRenderGraphResourceIdForSlot(2);

			uint32_t maxLightVertices = min(m_maxVerticesPerLightPath, MAX_LIGHT_PATH_VERTICES_HARD_LIMIT);

			uvec2 lightPathCountPerDim = (m_renderResolution + m_pixelsPerLightPath - uvec2(1, 1)) / m_pixelsPerLightPath;
			uint32_t allocatedVertices = lightPathCountPerDim.x * lightPathCountPerDim.y * (uint32_t)glm::round(maxLightVertices * ACTUAL_ALLOCATED_VERTICES_PER_PATH_RATIO);

			m_constantsGPU.getData()->maxVerticesPerLightPath = maxLightVertices;
			m_constantsGPU.getData()->lightPathsPerDim = lightPathCountPerDim;
			m_constantsGPU.getData()->maxAllocatedVertices = allocatedVertices;

			if (data.resolutionChanged)
			{
				m_lightPathHeadersGPU.allocate(lightPathCountPerDim.x * lightPathCountPerDim.y * 4, "lightPathHeaders");

				for (size_t i = 0; i < 2; ++i)
				{
					m_lightPathsGPU[i].allocate(allocatedVertices, "lightPathNodes");
				}

				m_pureLightPathHeadersGPU.allocate(m_renderResolution.x * m_renderResolution.y, "pureLightPathHeaders");
				m_pureLightPathNodesGPU.allocate(allocatedVertices, "pureLightPathNodes");
			}

			m_graph->setRenderGraphResourceBuffer(lightPathHeadersId, m_lightPathHeadersGPU.getBufferHandle());
			m_graph->setRenderGraphResourceBuffer(lightPathsNodesId0, m_lightPathsGPU[0].getBufferHandle());
			m_graph->setRenderGraphResourceBuffer(lightPathsNodesId1, m_lightPathsGPU[1].getBufferHandle());
			m_graph->setRenderGraphResourceBuffer(countersBufferId, m_countersGPU.getBufferHandle());

			m_graph->setRenderGraphResourceBuffer(pureLightPathHeadersId, m_pureLightPathHeadersGPU.getBufferHandle());
			m_graph->setRenderGraphResourceBuffer(pureLightPathNodesId, m_pureLightPathNodesGPU.getBufferHandle());
		}

	}

	JobHandle BidirectionalPathIntegratorSubStage::prepare(const RenderStage::PrepareData& params)
	{
		m_accStructProvider->prepareAccelerationStructure();
		

		RaytraceCommonResources::PrepareParams prepareParams;
		prepareParams.prepareTasksPool = params.prepareTasksPool;
		return m_raytraceCommon.prepare(prepareParams);
	}

	JobHandle BidirectionalPathIntegratorSubStage::update(const BidirectionalPathIntegratorSubStage::UpdateParams& params)
	{
		RaytraceCommonResources::UpdateParams p;
		p.targetOffsetScaleBias = params.targetOffsetScaleBias;
		p.raysPerFrame = params.raysPerFrame;
		p.renderResolution = m_renderResolution;
		p.sampleOffset = params.sampleOffset;
		p.spectralSampleOffset = params.sampleOffset; //TODO: should make sure that light paths and camera paths share the same wavelength sampleset and maybe try reuse some (?)
		p.updateTasksPool = params.stageUpdateContext->updateTasksPool;
		JobHandle h = m_raytraceCommon.update(p);
		m_environmentImportance.update(m_raytraceCommon.getConstantsView());

		m_lastUpdateParams = params;

		ivec2p lightPathNodesRange = m_lightPathNodesVar.getVec<ivec2p>();
		ivec2p cameraPathNodesRange = m_cameraPathNodesVar.getVec<ivec2p>();
		m_constantsGPU.getData()->lightAndCameraPathConstraints = uvec4(lightPathNodesRange.x, lightPathNodesRange.y, cameraPathNodesRange.x, cameraPathNodesRange.y);
		m_constantsGPU.getData()->cameraRayWorkGroupCount = DivRoundUp(glm::uvec2(m_lastUpdateParams.raysPerFrame.x, m_lastUpdateParams.raysPerFrame.y), glm::uvec2(WG_SIZE_CAM_STAGE.x, WG_SIZE_CAM_STAGE.y));
		m_constantsGPU.getData()->cameraWorkGroupSwizzleOffset = (uint32_t)params.sampleOffset;

		m_constantsGPU.flush();
		return h;
	}

	void BidirectionalPathIntegratorSubStage::recreateTexelCoordinatePermutationTexture(const RenderStage::RenderResolutionDependantResourcesData& data)
	{
		TextureDesc texDesc(ResourceDimension::TEXTURE_2D, ResourceFormat::R32_UINT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_TEXTURE | RESOURCE_USAGE_SAMPLED_TEXTURE, m_renderResolution.x, m_renderResolution.y, 1, 1);
		TextureHandle texelRemapTexture = data.resolutionDependantResourcesPool->requestTexture(texDesc, "Texel Remap");
		if (texelRemapTexture == m_texelRemapTexture) return;
		m_texelRemapTexture = texelRemapTexture;

		TextureViewDesc texViewDesc;
		texViewDesc.resourceUsage = RESOURCE_USAGE_SAMPLED_TEXTURE;
		texViewDesc.dimensions = ResourceDimension::TEXTURE_2D;
		texViewDesc.format = ResourceFormat::R32_UINT;

		m_texelRemapTextureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_texelRemapTexture, texViewDesc);
		
		Vector<uint32_t> remapping;
		remapping.resize(m_renderResolution.x * m_renderResolution.y);

		//TODO: after proper job system make this threaded (can permutate rows and columns separately), for now done here (this is stupidly slow, could also look for another way to produce these permutations)
		for (uint32_t y = 0; y < m_renderResolution.y; ++y)
		{
			for (uint32_t x = 0; x < m_renderResolution.x; ++x)
			{
				remapping[y * m_renderResolution.x + x] = y << 16 | x & 0xFFFF;
			}
		}

		uint32_t indexMax = m_renderResolution.x * m_renderResolution.y;

		for (uint32_t y = 0; y < m_renderResolution.y; ++y)
		{
			for (uint32_t x = 0; x < m_renderResolution.x; ++x)
			{
				uint32_t swapIndex = std::rand() % indexMax;
				std::swap(remapping[y * m_renderResolution.x + x], remapping[swapIndex]);
			}
		}

		TextureDataDefinition uploadDef;
		uploadDef.data = remapping.data();
		uploadDef.rowPitchInBytes = m_renderResolution.x * sizeof(uint32_t);

		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_texelRemapTexture, 0, 1, 0, 1, &uploadDef, GpuUploadStage::DURING_RENDER);
	}

	void BidirectionalPathIntegratorSubStage::getOutput(OutputResource resource, RenderGraphNode*& node, size_t& slotOut)
	{
		switch (resource)
		{
		case OutputResource::COLOR:
			node = m_accumulatePureLightPathResourcesNode;
			slotOut = 0;
			break;
		case OutputResource::MATERIAL_PARAMS0:
			node = m_cameraPathsNode;
			slotOut = 1;
			break;
		case OutputResource::MATERIAL_PARAMS1:
			node = m_cameraPathsNode;
			slotOut = 2;
			break;
		}
		
	}


	void BidirectionalPathIntegratorSubStage::sceneChanged()
	{
		m_raytraceCommon.sceneChanged();
	}
	
	
	
	void BidirectionalPathIntegratorSubStage::executeResetCounters(const RenderGraphNodeExecutionContext& exec)
	{
		BufferViewHandle counters = m_countersGPU.getView();
		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(&counters)},
		};
		m_resetCountersNodeUtility.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));

		m_resetCountersNodeUtility.dispatch(exec.cmdBuffer, 1, 1, 1);
		
	}

	void BidirectionalPathIntegratorSubStage::executeLightPathPass(const RenderGraphNodeExecutionContext& exec)
	{
		{
			m_lightPathHelperUtility.reserveNewDescriptorSet(0);
			DescriptorSetHandle descSetCommon = m_lightPathHelperUtility.getDescriptorSet(0);
			m_raytraceCommon.updateCommonResourcesToDescriptorSet(descSetCommon);


			TopLevelAccelerationStructureHandle accStruct = m_accStructProvider->getAccelerationStructure();
			BufferViewHandle lightPathHeaders = m_lightPathHeadersGPU.getBufferViewHandle();
			BufferViewHandle lightPathVertices = m_lightPathsGPU[0].getBufferViewHandle();
			BufferViewHandle counters = m_countersGPU.getView();

			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_constantsGPU.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&accStruct)},
				{2, 0, 1, DescriptorPtr(&lightPathHeaders)},
				{3, 0, 1, DescriptorPtr(&lightPathVertices)},
				{4, 0, 1, DescriptorPtr(&counters)},
			};

			m_lightPathHelperUtility.reserveAndUpdateDescriptorSet(3, updates, countOf(updates));

			BindlessTextureManager* texMngr = m_renderer->getTextureManager();
			BindlessBufferManager* buffMngr = m_renderer->getBufferManager();

			m_lightPathHelperUtility.setExternallyOwnedDescriptorSet(1, texMngr->getTextureArrayDescSet());
			m_lightPathHelperUtility.setExternallyOwnedDescriptorSet(2, buffMngr->getBufferArrayDescSet());

		}
		uvec2 lightPathsPerDim = m_constantsGPU.getData()->lightPathsPerDim;
		size_t lightPathsCount = lightPathsPerDim.x * lightPathsPerDim.y;
		glm::uvec3 dispatchArgs = DivRoundUp(glm::uvec3(lightPathsCount, 1, 1), WG_SIZE_LIGHT_STAGE);

		m_lightPathHelperUtility.dispatch(exec.cmdBuffer, dispatchArgs.x, dispatchArgs.y, dispatchArgs.z);
	}

	void BidirectionalPathIntegratorSubStage::executeLightPathSortPass(const RenderGraphNodeExecutionContext& exec)
	{
		{
			//these are just reserved without updating (they are empty, but because there is an assumption of no holes in the utility, this works around it. TODO: either remove unnecessery dependencies from the shader and just use descsets that are actually needed or make the utility deal with gaps in descset indices)
			m_lightPathSortHelperUtility.reserveNewDescriptorSet(0);
			m_lightPathSortHelperUtility.reserveNewDescriptorSet(1);
			m_lightPathSortHelperUtility.reserveNewDescriptorSet(2);

			BufferViewHandle lightPathHeaders = m_lightPathHeadersGPU.getBufferViewHandle();
			BufferViewHandle lightPathVerticesUnsorted = m_lightPathsGPU[0].getBufferViewHandle();
			BufferViewHandle lightPathVerticesSorted = m_lightPathsGPU[1].getBufferViewHandle();
			BufferViewHandle counters = m_countersGPU.getView();

			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_constantsGPU.getViewPtr())},
				{2, 0, 1, DescriptorPtr(&lightPathHeaders)},
				{3, 0, 1, DescriptorPtr(&lightPathVerticesSorted)},
				{4, 0, 1, DescriptorPtr(&counters)},
				{5, 0, 1, DescriptorPtr(&lightPathVerticesUnsorted)},
			};

			m_lightPathSortHelperUtility.reserveAndUpdateDescriptorSet(3, updates, countOf(updates));
		}
		uvec2 lightPathsPerDim = m_constantsGPU.getData()->lightPathsPerDim;
		size_t lightPathsCount = lightPathsPerDim.x * lightPathsPerDim.y;
		glm::uvec3 dispatchArgs = DivRoundUp(glm::uvec3(lightPathsCount, 1, 1), WG_SIZE_LIGHT_STAGE);

		m_lightPathSortHelperUtility.dispatch(exec.cmdBuffer, dispatchArgs.x, dispatchArgs.y, dispatchArgs.z);
	}

	void BidirectionalPathIntegratorSubStage::executeCameraPathPass(const RenderGraphNodeExecutionContext& exec)
	{
		{
			m_cameraPathHelperUtility.reserveNewDescriptorSet(0);
			DescriptorSetHandle descSetCommon = m_cameraPathHelperUtility.getDescriptorSet(0);
			m_raytraceCommon.updateCommonResourcesToDescriptorSet(descSetCommon);

			TextureViewHandle rtOutputUav = m_graph->getTextureViewFromNodeSlot(m_cameraPathsNode->getSortedIndex(), 0);
			TextureViewHandle rtDenoiseUav0 = m_graph->getTextureViewFromNodeSlot(m_cameraPathsNode->getSortedIndex(), 1);
			TextureViewHandle rtDenoiseUav1 = m_graph->getTextureViewFromNodeSlot(m_cameraPathsNode->getSortedIndex(), 2);
			TopLevelAccelerationStructureHandle accStruct = m_accStructProvider->getAccelerationStructure();
			

			BufferViewHandle lightPathHeaders = m_lightPathHeadersGPU.getBufferViewHandle();
			BufferViewHandle lightPathVertices = m_lightPathsGPU[1].getBufferViewHandle();
			BufferViewHandle counters = m_countersGPU.getView();

			DescriptorSetUpdate updates[] = {
				{0, 0, 1, DescriptorPtr(m_constantsGPU.getViewPtr())},
				{1, 0, 1, DescriptorPtr(&accStruct)},
				{2, 0, 1, DescriptorPtr(&lightPathHeaders)},
				{3, 0, 1, DescriptorPtr(&lightPathVertices)},
				{4, 0, 1, DescriptorPtr(&counters)},
				{5, 0, 1, DescriptorPtr(&rtOutputUav)},
				{6, 0, 1, DescriptorPtr(&rtDenoiseUav0)},
				{7, 0, 1, DescriptorPtr(&rtDenoiseUav1)},
				{8, 0, 1, DescriptorPtr(&m_texelRemapTextureView)},
			};

			m_cameraPathHelperUtility.reserveAndUpdateDescriptorSet(3, updates, countOf(updates));

			BindlessTextureManager* texMngr = m_renderer->getTextureManager();
			BindlessBufferManager* buffMngr = m_renderer->getBufferManager();

			m_cameraPathHelperUtility.setExternallyOwnedDescriptorSet(1, texMngr->getTextureArrayDescSet());
			m_cameraPathHelperUtility.setExternallyOwnedDescriptorSet(2, buffMngr->getBufferArrayDescSet());

		}

		glm::uvec3 dispatchArgs = DivRoundUp(glm::uvec3(m_lastUpdateParams.raysPerFrame.x, m_lastUpdateParams.raysPerFrame.y, 1), WG_SIZE_CAM_STAGE);

		m_cameraPathHelperUtility.dispatch(exec.cmdBuffer, dispatchArgs.x, dispatchArgs.y, dispatchArgs.z);;


	}

	void BidirectionalPathIntegratorSubStage::executePreparePureLightPathResources(const RenderGraphNodeExecutionContext& exec)
	{
		
		m_initPureLightPathsUtility.reserveNewDescriptorSet(0);
		DescriptorSetHandle descSetCommon = m_initPureLightPathsUtility.getDescriptorSet(0);
		m_raytraceCommon.updateCommonResourcesToDescriptorSet(descSetCommon);

		BufferViewHandle headers = m_pureLightPathHeadersGPU.getBufferViewHandle();
		DescriptorSetUpdate updates[] = {
			{5, 0, 1, DescriptorPtr(&headers)},
		};
		m_initPureLightPathsUtility.reserveNewDescriptorSet(1); //empty
		m_initPureLightPathsUtility.reserveNewDescriptorSet(2);  //empty
		m_initPureLightPathsUtility.reserveAndUpdateDescriptorSet(3, updates, countOf(updates));

		glm::uvec3 dispatchArgs = DivRoundUp(glm::uvec3(m_lastUpdateParams.raysPerFrame.x, m_lastUpdateParams.raysPerFrame.y, 1), WG_SIZE_CAM_STAGE);

		m_initPureLightPathsUtility.dispatch(exec.cmdBuffer, dispatchArgs.x, dispatchArgs.y, dispatchArgs.z);
	}
	void BidirectionalPathIntegratorSubStage::executeCalculatePureLightPaths(const RenderGraphNodeExecutionContext& exec)
	{
		m_calculatePureLightPathsUtility.reserveNewDescriptorSet(0);
		DescriptorSetHandle descSetCommon = m_calculatePureLightPathsUtility.getDescriptorSet(0);
		m_raytraceCommon.updateCommonResourcesToDescriptorSet(descSetCommon);
		TopLevelAccelerationStructureHandle accStruct = m_accStructProvider->getAccelerationStructure();


		BufferViewHandle pureLightPathHeaders = m_pureLightPathHeadersGPU.getBufferViewHandle();
		BufferViewHandle pureLightPathVertices = m_pureLightPathNodesGPU.getBufferViewHandle();

		BufferViewHandle lightPathHeaders = m_lightPathHeadersGPU.getBufferViewHandle();
		BufferViewHandle lightPathVertices = m_lightPathsGPU[1].getBufferViewHandle();
		BufferViewHandle counters = m_countersGPU.getView();

		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(m_constantsGPU.getViewPtr())},
			{1, 0, 1, DescriptorPtr(&accStruct)},
			{2, 0, 1, DescriptorPtr(&lightPathHeaders)},
			{3, 0, 1, DescriptorPtr(&lightPathVertices)},
			{4, 0, 1, DescriptorPtr(&counters)},
			{5, 0, 1, DescriptorPtr(&pureLightPathHeaders)},
			{6, 0, 1, DescriptorPtr(&pureLightPathVertices)},

		};

		m_calculatePureLightPathsUtility.reserveAndUpdateDescriptorSet(3, updates, countOf(updates));

		BindlessTextureManager* texMngr = m_renderer->getTextureManager();
		BindlessBufferManager* buffMngr = m_renderer->getBufferManager();

		m_calculatePureLightPathsUtility.setExternallyOwnedDescriptorSet(1, texMngr->getTextureArrayDescSet());
		m_calculatePureLightPathsUtility.setExternallyOwnedDescriptorSet(2, buffMngr->getBufferArrayDescSet());

		uvec2 lightPathsPerDim = m_constantsGPU.getData()->lightPathsPerDim;
		size_t lightPathsCount = lightPathsPerDim.x * lightPathsPerDim.y;
		glm::uvec3 dispatchArgs = DivRoundUp(glm::uvec3(lightPathsCount, 1, 1), WG_SIZE_LIGHT_STAGE);

		m_calculatePureLightPathsUtility.dispatch(exec.cmdBuffer, dispatchArgs.x, dispatchArgs.y, dispatchArgs.z);

	}
	void BidirectionalPathIntegratorSubStage::executeAccumulatePureLightPaths(const RenderGraphNodeExecutionContext& exec)
	{
		m_accumulatePathHelperUtility.reserveNewDescriptorSet(0);
		DescriptorSetHandle descSetCommon = m_accumulatePathHelperUtility.getDescriptorSet(0);
		m_raytraceCommon.updateCommonResourcesToDescriptorSet(descSetCommon);

		m_accumulatePathHelperUtility.reserveNewDescriptorSet(1); //empty
		m_accumulatePathHelperUtility.reserveNewDescriptorSet(2);  //empty

		BufferViewHandle pureLightPathHeaders = m_pureLightPathHeadersGPU.getBufferViewHandle();
		BufferViewHandle pureLightPathVertices = m_pureLightPathNodesGPU.getBufferViewHandle();
		TextureViewHandle rtOutputUav = m_graph->getTextureViewFromNodeSlot(m_accumulatePureLightPathResourcesNode->getSortedIndex(), 0);

		DescriptorSetUpdate updates[] = {
			{5, 0, 1, DescriptorPtr(&pureLightPathHeaders)},
			{6, 0, 1, DescriptorPtr(&pureLightPathVertices)},
			{7, 0, 1, DescriptorPtr(&rtOutputUav)},
		};

		m_accumulatePathHelperUtility.reserveAndUpdateDescriptorSet(3, updates, countOf(updates));

		glm::uvec3 dispatchArgs = DivRoundUp(glm::uvec3(m_lastUpdateParams.raysPerFrame.x, m_lastUpdateParams.raysPerFrame.y, 1), WG_SIZE_CAM_STAGE);

		m_accumulatePathHelperUtility.dispatch(exec.cmdBuffer, dispatchArgs.x, dispatchArgs.y, dispatchArgs.z);
	}

}