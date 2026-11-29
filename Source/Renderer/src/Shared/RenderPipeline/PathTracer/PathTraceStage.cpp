#include <Renderer/Shared/RenderPipeline/PathTracer/PathTraceStage.h>
#include <Renderer/Shared/RenderPipeline/PathTracer/PathTracerVariables.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/Utility/PipelineStateDescriptionUtility.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/SpectralUtility.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Math/RandUtility.h>
#include <Math/MathUtility.h>
#include <Gfx/GfxBasicTypesUtility.h>

#include <Renderer/Shared/TextureImpl.h>
#include <Renderer/Shared/BufferImpl.h>

#include <Renderer/Shared/RenderPipeline/PathTracer/BackwardsPathIntegratorSubStage.h>
#include <Renderer/Shared/RenderPipeline/PathTracer/BidirectionalPathIntegratorSubStage.h>

using namespace YAPT::MathUtils;

namespace YAPT
{


	PathTraceStage::PathTraceStage(BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr, PathIntegratorType type)
		:m_matMngr(matMngr),
		m_meshMngr(meshMngr),
		m_resolveTargetWidth(0),
		m_resolveTargetHeight(0),
		m_raysPerFrameDivisor(1),
		m_lastViewVersion(0),
		m_lastPunctualLightVersion(0),
		m_lastMeshVersion(0),
		m_lastMaterialVersion(0),
		m_lastRenderObjectVersion(0),
		m_accelerationStructureNeedsRebuild(true),
		m_lastEnvMap(nullptr),
		m_lastEnvIntensityScale(1.f),
		m_lastApertureRadius(0.f),
		m_lastFocusDistance(0.f)
	{
		switch (type)
		{
		case YAPT::PathTraceStage::PathIntegratorType::BACKWARDS:
			m_rtStage = new BackwardsPathIntegratorSubStage(false);
			break;
		case YAPT::PathTraceStage::PathIntegratorType::BACKWARDS_WITH_NEE:
			m_rtStage = new BackwardsPathIntegratorSubStage(true);
			break;
		case YAPT::PathTraceStage::PathIntegratorType::BIDIRECTIONAL:
			m_rtStage = new BidirectionalPathIntegratorSubStage();
			break;
		default:
			assert(!"Unknown PathIntegrator type");

		}
	}
	PathTraceStage::~PathTraceStage()
	{
		delete m_rtStage;
	}

	void PathTraceStage::initialize(const InitializeData& data)
	{
		CRendererConfiguration& config = getRenderer()->getConcreteRendererConfiguration();
		m_rendererVars.skybox = config.getTextureVariable(RVARNAME_SKYBOX);
		m_rendererVars.envIntensityScale = config.getFloatVariable(RVARNAME_ENV_INTENSITY_SCALE);
		m_rendererVars.apertureRadius = config.getFloatVariable(RVARNAME_CAMERA_APERTURE_RADIUS);
		m_rendererVars.focusDistance = config.getFloatVariable(RVARNAME_CAMERA_FOCUS_DISTANCE);
		m_rendererVars.accumulationDisable = config.getOptionsVariable(RVARNAME_ACCUMULATION_DISABLE);
		m_rendererVars.accumulationMaxFrames = config.getIntVariable(RVARNAME_ACCUMULATION_MAX_FRAMES);

		m_cmdBufferPool = Gfx::createCommandBufferPool(getRenderer()->getGfxHandle(), 1, Gfx::getQueueId(getRenderer()->getGfxHandle(), QueueType::QUEUE_TYPE_GRAPHICS), nullptr);

		m_rtStage->initialize(this, getRenderer(), getGraph(), m_matMngr, m_meshMngr, data);
		m_mergeStage.initialize(getRenderer(), getGraph(), data);

		m_accStructureHelper.init(getRenderer());

		m_firstTimeUpdate = true;
	}

	void PathTraceStage::createNodes()
	{
		m_rtStage->createNodes();
		m_mergeStage.createNodes();

		auto setupNodeConnection = [this](PathIntegratorSubStage::OutputResource outputId, CombineSamplesSubStage::InputResource inputId)
			{
				RenderGraphNode* node;
				size_t slot;
				m_rtStage->getOutput(outputId, node, slot);
				m_mergeStage.setInput(inputId, node, slot);
			};

		setupNodeConnection(PathIntegratorSubStage::OutputResource::COLOR, CombineSamplesSubStage::InputResource::COLOR);
		setupNodeConnection(PathIntegratorSubStage::OutputResource::MATERIAL_PARAMS0, CombineSamplesSubStage::InputResource::MATERIAL_PARAMS0);
		setupNodeConnection(PathIntegratorSubStage::OutputResource::MATERIAL_PARAMS1, CombineSamplesSubStage::InputResource::MATERIAL_PARAMS1);
	}

	void PathTraceStage::shutdown()
	{
		Gfx::destroyCommandBufferPool(getRenderer()->getGfxHandle(), m_cmdBufferPool);

		m_rtStage->shutdown();
		m_mergeStage.shutdown();
		m_accStructureHelper.deinit();
	}
	 
	void PathTraceStage::onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data)
	{

	
		m_resolveTargetWidth = data.newRenderResolutionWidth;
		m_resolveTargetHeight = data.newRenderResolutionHeight;

		uvec2 newRes = uvec2(m_resolveTargetWidth, m_resolveTargetHeight);

		m_rtStage->onRenderResolutionChanged(data, newRes);
		m_mergeStage.onRenderResolutionChanged(data, newRes);

		if (data.resolutionChanged)
		{
			clearAccumulatedFrames();
			updateEffectiveRaytraceResolution();
		}
	}

	bool PathTraceStage::hasCameraMoved()
	{
		uint64_t viewVersion = getRenderer()->getViewVersion();
		bool moved = viewVersion != m_lastViewVersion;
		m_lastViewVersion = viewVersion;
		return moved;
	}
	bool PathTraceStage::hasSceneChanged()
	{
		uint64_t meshVersion = getRenderer()->getMeshManager().getVersion();
		uint64_t materialVersion = getRenderer()->getMaterialManager().getVersion();
		uint64_t renderObjectVersion = getRenderer()->getRenderObjectManager().getVersion();
		bool objectsChanged = meshVersion != m_lastMeshVersion || materialVersion != m_lastMaterialVersion || renderObjectVersion != m_lastRenderObjectVersion;
		m_lastMeshVersion = meshVersion;
		m_lastMaterialVersion = materialVersion;
		m_lastRenderObjectVersion = renderObjectVersion;
		bool skymapChanged = m_rendererVars.skybox.get() != m_lastEnvMap;
		
		return objectsChanged || skymapChanged;
	}

	void PathTraceStage::onRenderGraphCompiled(const RenderGraphLifetimeData& data)
	{
		m_rtStage->onRenderGraphCompiled(data);
		m_mergeStage.onRenderGraphCompiled(data);
	}



	JobHandle PathTraceStage::prepare(const PrepareData& cntx)
	{
		return m_rtStage->prepare(cntx);
	}
	JobHandle PathTraceStage::update(const UpdateData& cntx)
	{

		float envIntensityScale = m_rendererVars.envIntensityScale.get();
		bool envIntensityChanged = envIntensityScale != m_lastEnvIntensityScale;
		m_lastEnvIntensityScale = envIntensityScale;

		float apertureRadius = m_rendererVars.apertureRadius.get();
		float focusDistance = m_rendererVars.focusDistance.get();
		bool lensChanged = apertureRadius != m_lastApertureRadius || focusDistance != m_lastFocusDistance;
		m_lastApertureRadius = apertureRadius;
		m_lastFocusDistance = focusDistance;

		uint64_t punctualLightVersion = getRenderer()->getLightManager()->getPunctualLightVersion();
		bool punctualLightsChanged = punctualLightVersion != m_lastPunctualLightVersion;
		m_lastPunctualLightVersion = punctualLightVersion;

		bool accumulationDisabled = m_rendererVars.accumulationDisable.get() != 0;
		int32_t maxAccumulatedFrames = m_rendererVars.accumulationMaxFrames.get();

		bool cameraMoved = hasCameraMoved();
		if (m_accelerationStructureNeedsRebuild || cameraMoved || envIntensityChanged || lensChanged || punctualLightsChanged || accumulationDisabled)
		{
			clearAccumulatedFrames();
		}

		bool accumulationFull = maxAccumulatedFrames > 0 && m_framesAccumulated >= (uint64_t)maxAccumulatedFrames;


		if (m_accelerationStructureNeedsRebuild || m_firstTimeUpdate)
		{
			updateInstanceOffsets();

			{
				PathIntegratorSubStage::SceneData sceneData = SceneInstanceData::gatherSceneData(getRenderer(), m_instanceOffsetPerRenderObject.data(), m_totalInstanceCount);
				m_rtStage->sceneChanged(sceneData);
			}
			

			m_lastEnvMap = m_rendererVars.skybox.get();
		}

		CombineSamplesSubStage::UpdateParams combineUpdate;
		combineUpdate.clearAccumulated = m_framesAccumulated == 0;
		combineUpdate.skipMerge = accumulationFull;
		combineUpdate.sourceTextureResolution = uvec2p(m_raysPerFrameWidth, m_raysPerFrameHeight);
		combineUpdate.samplesPerPixel = getCurrentNumberOfSamplesPerPixel() + 1;
		combineUpdate.targetOffsetScaleBias = getCurrentResolveTargetTexelOffsetParams();
		combineUpdate.targetTextureResolution = uvec2p(m_resolveTargetWidth, m_resolveTargetHeight);
		m_mergeStage.update(combineUpdate);

		PathIntegratorSubStage::UpdateParams integratorUpdate;
		integratorUpdate.stageUpdateContext = &cntx;
		integratorUpdate.sampleOffset = getCurrentNumberOfSamplesPerPixel();
		integratorUpdate.targetOffsetScaleBias = getCurrentResolveTargetTexelOffsetParams();
		integratorUpdate.raysPerFrame = uvec2p(m_raysPerFrameWidth, m_raysPerFrameHeight);
		JobHandle h = m_rtStage->update(integratorUpdate);

		if (!accumulationFull)
		{
			updateAccumulatedFrames();
		}

		return h;
	}

	void PathTraceStage::beforeExecute(const ExecuteData& data)
	{
		if (m_accelerationStructureNeedsRebuild || m_firstTimeUpdate)
		{
			Gfx::resetCommandPool(getRenderer()->getGfxHandle(), m_cmdBufferPool);
			CommandBufferHandle buff = Gfx::startRecording(getRenderer()->getGfxHandle(), m_cmdBufferPool, 0);

			m_accStructureHelper.updateBottomLevelStructures(buff);

			MaterialPerSubmeshArray* materials = getRenderer()->getRenderObjectManager().getAllMaterials();
			MaterialManager& matMngr = getRenderer()->getMaterialManager();
			auto assignPerInstanceParams = [this, materials, &matMngr](size_t arrayIndex, RenderObjectId id, size_t submeshIndex, uint32_t& instanceIdOut, uint32_t& instanceMaskOut, size_t& hitGroupShaderTableOffset, bool& forceNonOpaqueOut)
				{
					size_t shdTblOffset = m_instanceOffsetPerRenderObject[arrayIndex];

					instanceIdOut = (uint32_t)(shdTblOffset + submeshIndex);
					instanceMaskOut = ~0;
					hitGroupShaderTableOffset = (shdTblOffset + submeshIndex);

					//alpha tested materials need their candidate hits reported
					forceNonOpaqueOut = false;
					if (!materials[arrayIndex].empty())
					{
						MaterialIndex matId = materials[arrayIndex].getMaterialIDForSubmeshIndex(submeshIndex);
						forceNonOpaqueOut = matId != InvalidMaterialId && matMngr.getMaterialInternal(matId)->getMaterialParams().alphaCutoff > 0.f;
					}
				};

			m_accStructureHelper.updateTopLevelStructures(buff, assignPerInstanceParams);

			Gfx::stopRecording(getRenderer()->getGfxHandle(), buff);
			data.commandBuffersOut->push(buff);

			m_firstTimeUpdate = false;
			m_accelerationStructureNeedsRebuild = false;
		}
	}
	
	void PathTraceStage::updateInstanceOffsets()
	{
		m_instanceOffsetPerRenderObject.resize(getRenderer()->getRenderObjectManager().getNumberOfObjects());
		m_totalInstanceCount = SceneInstanceData::computeInstanceOffsets(getRenderer(), m_instanceOffsetPerRenderObject.data());
	}

	void PathTraceStage::prepareAccelerationStructure()
	{
		bool sceneHasChanges = hasSceneChanged() || m_firstTimeUpdate;
		bool accelerationStructureShouldBeRebuilt = sceneHasChanges;

		m_accelerationStructureNeedsRebuild = m_accelerationStructureNeedsRebuild || accelerationStructureShouldBeRebuilt;

	}

	TopLevelAccelerationStructureHandle PathTraceStage::getAccelerationStructure()
	{
		return m_accStructureHelper.getTopLevelAccelerationStructure();
	}

	RenderStageConnection PathTraceStage::getOutputConnection(size_t id)
	{
		RenderStageConnection conn;
		switch (id)
		{
		case RAYTRACE_STAGE_CONNECTION_COLOR:
		{
			m_mergeStage.getOutput(CombineSamplesSubStage::OutputResource::COLOR, &conn.node, conn.slot);
			break;
		}
		default:
			assert(false && "Stage connection id not recognized");
		}
		return conn;
	}
	void PathTraceStage::setInputConnection(size_t id, const RenderStageConnection& connection)
	{
		assert(false && "PathTraceStage accepts nothing as input!");
	}

	void PathTraceStage::clearAccumulatedFrames() 
	{ 
		m_framesAccumulated = 0;
	};

	void PathTraceStage::updateAccumulatedFrames()
	{
		++m_framesAccumulated;
	}
	
	void PathTraceStage::updateEffectiveRaytraceResolution()
	{
		m_raysPerFrameWidth = m_resolveTargetWidth / m_raysPerFrameDivisor;
		m_raysPerFrameHeight = m_resolveTargetHeight / m_raysPerFrameDivisor;
	}


	void PathTraceStage::setRayTraceResolutionReductionFactor(uint32_t factor)
	{
		assert(factor < 32);
		m_raysPerFrameDivisor = 1 << factor;

		assert(factor < m_resolveTargetWidth);
		assert(factor < m_resolveTargetHeight);

		clearAccumulatedFrames();
		updateEffectiveRaytraceResolution();
	}

	uvec4p PathTraceStage::getCurrentResolveTargetTexelOffsetParams()
	{    
		//scale & bias
		uint64_t frameIndex = m_framesAccumulated % (m_raysPerFrameDivisor * m_raysPerFrameDivisor);
		return glm::uvec4(m_raysPerFrameDivisor, m_raysPerFrameDivisor, frameIndex % m_raysPerFrameDivisor, frameIndex / m_raysPerFrameDivisor);
	}
	vec2p PathTraceStage::getCurrentRayGenerationOffset()
	{
		glm::uvec4 p = getCurrentResolveTargetTexelOffsetParams();
		glm::uvec2 pixelOffset(p.z, p.w);
		float targetPixelWidth = 1.f / m_resolveTargetWidth;
		float targetPixelHeight = 1.f / m_resolveTargetHeight;

		return vec2p(pixelOffset.x * targetPixelWidth, pixelOffset.y * targetPixelHeight);
	}

	uint64_t PathTraceStage::getCurrentNumberOfSamplesPerPixel()
	{
		uint32_t iterationsToFullResolution = m_raysPerFrameDivisor * m_raysPerFrameDivisor;
		uint64_t v = m_framesAccumulated / iterationsToFullResolution;
		return v;
	}
	
	  
}