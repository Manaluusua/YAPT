#include <PathTracer/RaytraceCommonResources.h>
#include <PathTracer/PathTracerVariables.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/MaterialManager.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Math/MathUtility.h>
#include <Math/RandUtility.h>
#include <Renderer/Shared/Utility/SpectralUtility.h>
#include <Renderer/Shared/TextureImpl.h>
#include <array>
#include <numeric>

namespace YAPT
{
	

	RaytraceCommonResources::RaytraceCommonResources()
		:m_environmentImportance(nullptr),
		m_lightDataGPU(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER),
		m_instanceLightSelectionPDFs(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, true, false),
		m_randomSamples(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, true),
		m_worldBoundsVersions{}
	{

	}

	RaytraceCommonResources::~RaytraceCommonResources()
	{

	}

	void RaytraceCommonResources::initialize( CRenderer* rend, RenderResourcesPool* resourcesPool, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr, const EnvironmentImportanceMap* environmentImportance)
	{
		m_renderer = rend;
		m_materialMngr = matMngr;
		m_meshMngr = meshMngr;
		m_environmentImportance = environmentImportance;

		CRendererConfiguration& config = m_renderer->getConcreteRendererConfiguration();
		m_rendererVars.regularizeAfterVertices = config.getIntVariable(RVARNAME_REGULARIZE_AFTER_VERTICES);
		m_rendererVars.apertureRadius = config.getFloatVariable(RVARNAME_CAMERA_APERTURE_RADIUS);
		m_rendererVars.focusDistance = config.getFloatVariable(RVARNAME_CAMERA_FOCUS_DISTANCE);
		m_rendererVars.envIntensityScale = config.getFloatVariable(RVARNAME_ENV_INTENSITY_SCALE);
		m_rendererVars.skybox = config.getTextureVariable(RVARNAME_SKYBOX);

		m_rayTraceConstants.init(resourcesPool);
		m_randomSamples.init(resourcesPool);

		m_instanceData.init(m_renderer, matMngr, meshMngr);
		m_lightDataGPU.init(m_renderer->getGfxHandle());
		m_instanceLightSelectionPDFs.init(m_renderer->getGfxHandle());

	}
	void RaytraceCommonResources::shutdown()
	{
		m_instanceData.shutdown();
		m_lightDataGPU.free();
		m_instanceLightSelectionPDFs.free();
	}

	JobHandle RaytraceCommonResources::prepare(const RaytraceCommonResources::PrepareParams& params)
	{
		JobHandle jobsToWait[1];
		jobsToWait[0] = setupWorldBoundsJob(params.prepareTasksPool);
		return params.prepareTasksPool->combineDependencies(jobsToWait, countOf(jobsToWait));
	}

	JobHandle RaytraceCommonResources::update(const RaytraceCommonResources::UpdateParams& params)
	{
		RaytraceConstantData* rtConstants = m_rayTraceConstants.getData();
		float targetPixelWidth = 1.f / params.renderResolution.x;
		float targetPixelHeight = 1.f / params.renderResolution.y;

		//ray offset
		vec2p rayUVOffset(0.5 * targetPixelWidth, 0.5 * targetPixelHeight); //move to pixel center

		vec4 camPos(0.f, 0.f, 0.f, 1.f);
		mat4 worldToView = m_renderer->getCurrentRenderView().getView();
		mat4 viewToWorld = glm::inverse(worldToView);
		camPos = viewToWorld * camPos;

		uint32_t flags = 0;

		rtConstants->maxRayDepth = 32;

		{
			int32_t regularizeAfter = m_rendererVars.regularizeAfterVertices.get();
			rtConstants->regularizeAfterVertices = regularizeAfter < 0 ? 0u : (uint32_t)regularizeAfter;
		}

		rtConstants->rayUVOffset = rayUVOffset;
		rtConstants->cameraPosition = camPos;
		rtConstants->targetTexDimensions = vec4p(params.renderResolution.x, params.renderResolution.y, targetPixelWidth, targetPixelHeight);
		rtConstants->targetOffsetScaleBias = params.targetOffsetScaleBias;
		rtConstants->flags = flags;

		mat4 viewToUVTransform = fromPlatformNDCToTextureSpace(m_renderer->getGfxHandle()) * m_renderer->getCurrentRenderView().getProjectionPlatform();
		mat4 uvToViewTransform = glm::inverse(viewToUVTransform);
		

		rtConstants->uvToView = uvToViewTransform;
		rtConstants->viewToWorld = viewToWorld;
		rtConstants->viewToUV = viewToUVTransform;
		rtConstants->worldToView = worldToView;
		{
			float apertureRadius = max(0.f, m_rendererVars.apertureRadius.get());
			float focusDistance = max(1e-4f, m_rendererVars.focusDistance.get());

			//view space forward is along +z or -z depending on the projection convention, center of the near plane tells which
			vec4 nearPlaneCenter = uvToViewTransform * vec4(0.5f, 0.5f, 0.f, 1.f);
			float forwardZSign = (nearPlaneCenter.z / nearPlaneCenter.w) < 0.f ? -1.f : 1.f;

			rtConstants->lensParams = vec4p(apertureRadius, focusDistance, forwardZSign, 0.f);
		}

		{
			LightManager* lightManager = m_renderer->getLightManager();
			rtConstants->punctualLightCount = (uint32_t)lightManager->getPunctualLightCount();
			rtConstants->lightCount = (uint32_t)lightManager->getLightReferenceCount() + rtConstants->punctualLightCount;
		}

		rtConstants->envIntensityScale = m_rendererVars.envIntensityScale.get();

		//update samples
		if ((params.sampleOffset % NUMBER_OF_RANDOM_SAMPLES) == 0)
		{
			updateSamples(params.sampleOffset);
		}


		{
			
			rtConstants->worldBoundsMax = vec4p(m_worldBounds.max, 0.f);
			rtConstants->worldBoundsMin = vec4p(m_worldBounds.min, 0.f);
		}

		JobHandle jobsToWait[1];
		jobsToWait[0] = setupLightDataJob(params.updateTasksPool); //need to schedule this in update for now since bindlessmaterialmanager gets updated in update: once its jobified can move this earlier
		return params.updateTasksPool->combineDependencies(jobsToWait, countOf(jobsToWait));
	}

	void RaytraceCommonResources::setupCommonSamplers(CRenderer* rend, PipelineLayoutHelper& helper, const ShaderPipelineReflection& refl, ShaderModuleType mod)
	{
		{
			SamplerHandle samplerHandleLinRep = rend->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_REPEAT);
			SamplerHandle samplerHandleNearestRep = rend->getCoreResources()->getDefaultSampler(DefaultSamplerType::NEAREST_REPEAT);
			SamplerHandle samplerHandleLinClamp = rend->getCoreResources()->getDefaultSampler(DefaultSamplerType::LINEAR_CLAMP);

			helper.setStaticSamplers("g_colorSampler", refl, mod, &samplerHandleLinRep);
			helper.setStaticSamplers("g_pointSampler", refl, mod, &samplerHandleNearestRep);
			helper.setStaticSamplers("g_lutSampler", refl, mod, &samplerHandleLinClamp);
		}
	}

	void RaytraceCommonResources::updateCommonResourcesToDescriptorSet(DescriptorSetHandle handle)
	{
		BufferViewHandle meshEntriesBuffer = m_meshMngr->getBufferViewHandle();
		BufferViewHandle materialEntriesBuffer = m_materialMngr->getBufferViewHandle();
		BufferViewHandle renderObjectsMatMeshBufferHandle = m_instanceData.getMaterialAndMeshIndicesBufferView();
		BufferViewHandle renderObjectsTransformBufferHandle = m_instanceData.getTransformsBufferView();
		BufferViewHandle lightsBufferHandle = m_lightDataGPU.getBufferViewHandle();
		BufferViewHandle instanceLightPDFsHandle = m_instanceLightSelectionPDFs.getBufferViewHandle();

		TextureViewHandle noiseTex = m_renderer->getCoreResources()->getDefaultTextureView(DefaultTextureType::NOISE);

		TextureViewHandle singleScatterAlbedoNoFresnel = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleScatterDirectionalAlbedoNoFresnel();
		TextureViewHandle singleScatterAverageAlbedoNoFresnel = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleScatterAverageDirectionalAlbedoNoFresnel();
		TextureViewHandle singleAndMultiScatterAlbedo = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleAndMultiScatterDirectionalAlbedo();
		TextureViewHandle singleAndMultiScatterAverageAlbedo = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleAndMultiScatterAverageDirectionalAlbedo();
		TextureViewHandle singleScatterAlbedoTranslucentDenser = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleScatterDirectionalAlbedoTranslucentToDenser();
		TextureViewHandle singleScatterAverageAlbedoTranslucentLighter = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleScatterDirectionalAlbedoTranslucentToLighter();

		TextureViewHandle singleScatterAvgAlbedoTranslucentDenser = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleScatterAverageAlbedoTranslucentToDenser();
		TextureViewHandle singleScatterAvgAverageAlbedoTranslucentLighter = m_renderer->getCoreResources()->getMultiScatteringLUTs().getSingleScatterAverageAlbedoTranslucentToLighter();

		TextureViewHandle sheenDirectionalAlbedo = m_renderer->getCoreResources()->getMultiScatteringLUTs().getDirectionalAlbedoSheen();

		TextureViewHandle cieLUT = m_renderer->getCoreResources()->getSpectralUtility().getXYZColorMatchingLUT();
		TextureViewHandle d65LUT = m_renderer->getCoreResources()->getSpectralUtility().getD65IlluminantLUT();
		TextureViewHandle toSRGBLUT = m_renderer->getCoreResources()->getSpectralUtility().getSRGBToSPDLUT();
		TextureViewHandle toREC2020LUT = m_renderer->getCoreResources()->getSpectralUtility().getREC2020ToSPDLUT();


		DescriptorSetUpdate updates[] = {
			{1, 0, 1, DescriptorPtr(m_rayTraceConstants.getViewPtr())},
			{2, 0, 1, DescriptorPtr(m_randomSamples.getViewPtr())},
			{3, 0, 1, DescriptorPtr(&renderObjectsTransformBufferHandle)},
			{4, 0, 1, DescriptorPtr(&renderObjectsMatMeshBufferHandle)},
			{5, 0, 1, DescriptorPtr(&lightsBufferHandle)},
			{6, 0, 1, DescriptorPtr(&materialEntriesBuffer)},
			{7, 0, 1, DescriptorPtr(&meshEntriesBuffer)},
			

			{12, 0, 1, DescriptorPtr(&noiseTex)},

			{13, 0, 1, DescriptorPtr(&singleScatterAlbedoNoFresnel)},
			{14, 0, 1, DescriptorPtr(&singleScatterAverageAlbedoNoFresnel)},
			{15, 0, 1, DescriptorPtr(&singleAndMultiScatterAlbedo)},
			{16, 0, 1, DescriptorPtr(&singleAndMultiScatterAverageAlbedo)},
			{17, 0, 1, DescriptorPtr(&singleScatterAlbedoTranslucentDenser)},
			{18, 0, 1, DescriptorPtr(&singleScatterAverageAlbedoTranslucentLighter)},
			{19, 0, 1, DescriptorPtr(&singleScatterAvgAlbedoTranslucentDenser)},
			{20, 0, 1, DescriptorPtr(&singleScatterAvgAverageAlbedoTranslucentLighter)},
			{21, 0, 1, DescriptorPtr(&sheenDirectionalAlbedo)},

			{22, 0, 1, DescriptorPtr(&cieLUT)},
			{23, 0, 1, DescriptorPtr(&d65LUT)},
			{24, 0, 1, DescriptorPtr(&toREC2020LUT)},
			{25, 0, 1, DescriptorPtr(&toSRGBLUT)},
			{26, 0, 1, DescriptorPtr(&instanceLightPDFsHandle)},
		};

		Gfx::updateDescriptorSet(m_renderer->getGfxHandle(), handle, updates, countOf(updates));

		if (m_environmentImportance != nullptr)
		{
			TextureViewHandle importance = m_environmentImportance->getView();
			DescriptorSetUpdate importanceUpdate = { 27, 0, 1, DescriptorPtr(&importance) };
			Gfx::updateDescriptorSet(m_renderer->getGfxHandle(), handle, &importanceUpdate, 1);
		}
	}

	void RaytraceCommonResources::sceneChanged()
	{
		m_instanceData.update();

		//update miss
		{
			RCPtr<Texture> skymap = m_rendererVars.skybox.get();
			RaytraceConstantData* rtConstants = m_rayTraceConstants.getData();

			bool hasValidEnvtex = false;

			if (skymap != nullptr)
			{
				if (skymap->getDesc().dimension == ResourceDimension::TEXTURE_CUBEMAP)
				{
					hasValidEnvtex = true;
					rtConstants->envType = ENVIRONMENT_TYPE_CUBE;

				}
				else if (skymap->getDesc().dimension == ResourceDimension::TEXTURE_2D)
				{
					hasValidEnvtex = true;
					rtConstants->envType = ENVIRONMENT_TYPE_LONGLAT;
				}
			}

			if (hasValidEnvtex)
			{
				rtConstants->envTextureIndex = static_cast<TextureImpl*>(skymap.get())->getBindlessResourceArrayIndex();
			}
			else
			{
				rtConstants->envType = ENVIRONMENT_TYPE_NONE;
				rtConstants->envTextureIndex = uint32_t(-1);
			}
		}

	}

	namespace
	{
		float luminance(const vec3& c)
		{
			return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
		}

		//turns light power estimates into selection probabilities. A share is spread uniformly so that lights with a poor estimate are still found
		void calculateSelectionPDFs(Vector<float>& weightsToPDFs)
		{
			constexpr float UNIFORM_SHARE = 0.1f;
			size_t count = weightsToPDFs.size();
			double total = 0;
			for (float w : weightsToPDFs)
			{
				total += w;
			}

			float uniformShare = total > 0 ? UNIFORM_SHARE : 1.f;
			for (float& w : weightsToPDFs)
			{
				float powerShare = total > 0 ? float(w / total) : 0.f;
				w = (1.f - uniformShare) * powerShare + uniformShare / count;
			}
		}

		//Vose's alias method: entry i is picked with probability threshold, otherwise its alias
		void buildAliasTable(const Vector<float>& pdfs, Vector<float>& thresholds, Vector<uint32_t>& aliases)
		{
			size_t count = pdfs.size();
			thresholds.resize(count);
			aliases.resize(count);

			Vector<float> scaled(count);
			Vector<uint32_t> smallEntries;
			Vector<uint32_t> largeEntries;
			for (size_t i = 0; i < count; ++i)
			{
				scaled[i] = pdfs[i] * count;
				(scaled[i] < 1.f ? smallEntries : largeEntries).push_back(uint32_t(i));
			}

			while (!smallEntries.empty() && !largeEntries.empty())
			{
				uint32_t s = smallEntries.back();
				smallEntries.pop_back();
				uint32_t l = largeEntries.back();
				largeEntries.pop_back();

				thresholds[s] = scaled[s];
				aliases[s] = l;
				scaled[l] = (scaled[l] + scaled[s]) - 1.f;
				(scaled[l] < 1.f ? smallEntries : largeEntries).push_back(l);
			}

			for (uint32_t i : largeEntries)
			{
				thresholds[i] = 1.f;
				aliases[i] = i;
			}
			for (uint32_t i : smallEntries)
			{
				thresholds[i] = 1.f;
				aliases[i] = i;
			}
		}
	}

	float RaytraceCommonResources::estimateMeshLightPower(size_t meshLightIndex) const
	{
		const LightManager::LightReference& ref = m_renderer->getLightManager()->getAllLightReferences()[meshLightIndex];
		RenderObjectManager& roMngr = m_renderer->getRenderObjectManager();
		MaterialIndex matId = roMngr.getMaterialForId(ref.objectId).getMaterialIDForSubmeshIndex(ref.submeshIndex);
		const MaterialParameters& matParams = m_renderer->getMaterialManager().getMaterialInternal(matId)->getMaterialParams();

		//the emitting area is approximated from the object bounds (half the box surface is the area of a flat emitter filling it)
		AABB bounds = roMngr.getBoundsForId(ref.objectId);
		vec3 extent = bounds.max - bounds.min;
		float area = extent.x * extent.y + extent.y * extent.z + extent.z * extent.x;

		float emission = luminance(matParams.emissive);
		if (emission <= 0.f)
		{
			emission = 1.f; //emission only from a texture, its average is unknown here
		}
		float sides = (matParams.materialMask & MaterialMask_TwoSided) != 0 ? 2.f : 1.f;
		return glm::pi<float>() * emission * area * sides;
	}

	float RaytraceCommonResources::estimatePunctualLightPower(const PunctualLightParameters& light) const
	{
		float intensity = luminance(light.intensity);
		switch (light.type)
		{
		case LightType::POINT:
			return 4.f * glm::pi<float>() * intensity;
		case LightType::SPOT:
			return 2.f * glm::pi<float>() * (1.f - 0.5f * (light.cosInnerAngle + light.cosOuterAngle)) * intensity;
		case LightType::DIRECTIONAL:
		{
			vec3 extent = (m_worldBounds.max - m_worldBounds.min) * 0.5f;
			return glm::pi<float>() * glm::dot(extent, extent) * intensity;
		}
		}
		return intensity;
	}

	float RaytraceCommonResources::uploadLightData()
	{
		LightManager* lightManager = m_renderer->getLightManager();
		RenderObjectManager& roMngr = m_renderer->getRenderObjectManager();

		size_t meshLightCount = lightManager->getLightReferenceCount();
		size_t punctualLightCount = lightManager->getPunctualLightCount();
		size_t lightCount = meshLightCount + punctualLightCount;

		size_t instanceEntries = max((size_t)1, m_instanceData.getInstanceCount());
		if (instanceEntries > m_instanceLightSelectionPDFs.getAllocatedEntryCount())
		{
			m_instanceLightSelectionPDFs.allocate(instanceEntries, "InstanceLightSelectionPDFs");
		}

		if (lightCount == 0)
		{
			if (m_lightDataGPU.getAllocatedEntryCount() == 0)
			{
				m_lightDataGPU.allocate(1, "EmissiveObjectsReferences");
			}
			char* instancePDFs = m_instanceLightSelectionPDFs.map(0, instanceEntries);
			memset(instancePDFs, 0, instanceEntries * sizeof(float));
			m_instanceLightSelectionPDFs.unmap();
			return 0.f;
		}

		const PunctualLightParameters* punctualLights = lightManager->getAllPunctualLights();

		m_lightSelectionPDFs.resize(lightCount);
		for (size_t i = 0; i < meshLightCount; ++i)
		{
			m_lightSelectionPDFs[i] = estimateMeshLightPower(i);
		}
		m_punctualSelectionPDFs.resize(punctualLightCount);
		for (size_t i = 0; i < punctualLightCount; ++i)
		{
			float power = estimatePunctualLightPower(punctualLights[i]);
			m_lightSelectionPDFs[meshLightCount + i] = power;
			m_punctualSelectionPDFs[i] = power;
		}
		const float totalPower = std::accumulate(m_lightSelectionPDFs.begin(), m_lightSelectionPDFs.end(), 0.f);
		calculateSelectionPDFs(m_lightSelectionPDFs);
		buildAliasTable(m_lightSelectionPDFs, m_lightAliasThresholds, m_lightAliasIndices);
		if (punctualLightCount > 0)
		{
			calculateSelectionPDFs(m_punctualSelectionPDFs);
			buildAliasTable(m_punctualSelectionPDFs, m_punctualAliasThresholds, m_punctualAliasIndices);
		}

		if (lightCount > m_lightDataGPU.getAllocatedEntryCount())
		{
			m_lightDataGPU.allocate(lightCount, "EmissiveObjectsReferences");
		}

		char* instancePDFs = m_instanceLightSelectionPDFs.map(0, instanceEntries);
		memset(instancePDFs, 0, instanceEntries * sizeof(float));

		char* dstPtr = m_lightDataGPU.map(0, lightCount);
		const LightManager::LightReference* refs = lightManager->getAllLightReferences();
		for (size_t i = 0; i < meshLightCount; ++i)
		{
			const LightManager::LightReference& ref = refs[i];
			MeshIndex meshId = roMngr.getMeshForId(ref.objectId);
			const mat4& t = roMngr.getWorldMatrixForId(ref.objectId);
			mat4p invTransp = glm::transpose(glm::inverse(t));
			size_t meshIndex = m_meshMngr->getFirstEntryIndex(meshId, roMngr.getPoseForId(ref.objectId)) + ref.submeshIndex;
			size_t matIndex = m_materialMngr->getEntryIndexForMaterialId(roMngr.getMaterialForId(ref.objectId).getMaterialIDForSubmeshIndex(ref.submeshIndex));
			AABB bounds = roMngr.getBoundsForId(ref.objectId);
			vec3p c = bounds.center();
			float radius = bounds.radius();
			size_t renderObjectDataIndex = roMngr.getDataIndexForRenderObjectId(ref.objectId);

			LightEntryGPU gpuEntry;
			memset(&gpuEntry, 0, sizeof(LightEntryGPU));
			gpuEntry.transform = t;
			gpuEntry.transformInvTransp = invTransp;
			gpuEntry.meshIndex = (uint32_t)meshIndex;
			gpuEntry.matIndex = (uint32_t)matIndex;
			gpuEntry.centerRadius = vec4p(c.x, c.y, c.z, radius);
			gpuEntry.instanceIndex = uint32_t(m_instanceData.getInstanceOffset(renderObjectDataIndex) + ref.submeshIndex);
			gpuEntry.lightType = LIGHT_TYPE_MESH;
			gpuEntry.selectionPDF = m_lightSelectionPDFs[i];
			gpuEntry.aliasThreshold = m_lightAliasThresholds[i];
			gpuEntry.aliasIndex = m_lightAliasIndices[i];

			memcpy(dstPtr + i * m_lightDataGPU.getAlignedEntrySize(), &gpuEntry, sizeof(LightEntryGPU));

			if (gpuEntry.instanceIndex < instanceEntries)
			{
				memcpy(instancePDFs + gpuEntry.instanceIndex * sizeof(float), &gpuEntry.selectionPDF, sizeof(float));
			}
		}

		for (size_t i = 0; i < punctualLightCount; ++i)
		{
			const PunctualLightParameters& light = punctualLights[i];
			size_t lightIndex = meshLightCount + i;

			LightEntryGPU gpuEntry;
			memset(&gpuEntry, 0, sizeof(LightEntryGPU));
			switch (light.type)
			{
			case LightType::POINT: gpuEntry.lightType = LIGHT_TYPE_POINT; break;
			case LightType::SPOT: gpuEntry.lightType = LIGHT_TYPE_SPOT; break;
			case LightType::DIRECTIONAL: gpuEntry.lightType = LIGHT_TYPE_DIRECTIONAL; break;
			}
			gpuEntry.instanceIndex = uint32_t(-1);
			gpuEntry.positionCosInner = vec4p(light.positionWS, light.cosInnerAngle);
			gpuEntry.directionCosOuter = vec4p(light.directionWS, light.cosOuterAngle);
			gpuEntry.intensity = vec4p(light.intensity, 0.f);
			gpuEntry.selectionPDF = m_lightSelectionPDFs[lightIndex];
			gpuEntry.aliasThreshold = m_lightAliasThresholds[lightIndex];
			gpuEntry.aliasIndex = m_lightAliasIndices[lightIndex];
			gpuEntry.punctualSelectionPDF = m_punctualSelectionPDFs[i];
			gpuEntry.punctualAliasThreshold = m_punctualAliasThresholds[i];
			gpuEntry.punctualAliasIndex = m_punctualAliasIndices[i];

			memcpy(dstPtr + lightIndex * m_lightDataGPU.getAlignedEntrySize(), &gpuEntry, sizeof(LightEntryGPU));
		}

		m_lightDataGPU.unmap();
		m_instanceLightSelectionPDFs.unmap();
		return totalPower;
	}

	JobHandle RaytraceCommonResources::setupLightDataJob(JobScheduler* threadPool)
	{
		auto uploadLightDataJob = [](void* usrData)
		{
			RaytraceCommonResources* resources = static_cast<RaytraceCommonResources*>(usrData);
			resources->m_rayTraceConstants.getData()->lightPower = resources->uploadLightData();
			resources->m_rayTraceConstants.flush();
		};

		return threadPool->submit(uploadLightDataJob, this);
	}


	JobHandle RaytraceCommonResources::setupWorldBoundsJob(JobScheduler* threadPool)
	{
		const std::array<uint64_t, 3> versions = { m_renderer->getRenderObjectManager().getVersion(), m_renderer->getMeshManager().getVersion(), m_renderer->getPoseSlotManager().getPoseVersion() };
		if (versions == m_worldBoundsVersions) return {};
		m_worldBoundsVersions = versions;

		constexpr size_t MIN_ITEMS_PER_JOB = 100;
		const AABB* objectBounds = m_renderer->getRenderObjectManager().getAllBounds();
		size_t count = m_renderer->getRenderObjectManager().getNumberOfObjects();
		size_t numberOfJobs = max(size_t(1), min(size_t(m_combineBoundsJobs.size()), count / MIN_ITEMS_PER_JOB));
		size_t operationsPerJob = (count + numberOfJobs - 1) / numberOfJobs;

		std::array<JobHandle, COMBINE_BOUNDS_MAX_JOBS> deps;

		if (count == 0)
		{
			return {};
		}

		auto combineBoundsJob = [](void* usrData)
			{
				CombineBoundsJobItem* item = static_cast<CombineBoundsJobItem*>(usrData);
				AABB combinedBounds = AABB::createEmpty();
				for (size_t i = 0; i < item->boundsCount; ++i)
				{
					size_t index = item->boundsOffset + i;
					const AABB& b = item->objectBounds[index];

					combinedBounds.encapsulate(b);
				}

				item->combinedBounds = combinedBounds;

			};

		auto combineBoundsFinalJob = [](void* usrData)
		{
			RaytraceCommonResources* res = static_cast<RaytraceCommonResources*>(usrData);
			AABB worldBounds = AABB::createEmpty();
			for (size_t i = 0; i < res->m_combineBoundsJobs.size(); ++i)
			{
				worldBounds.encapsulate(res->m_combineBoundsJobs[i].combinedBounds);
			}
			res->m_worldBounds = worldBounds;
		};

		size_t offset = 0;
		for (size_t i = 0; i < m_combineBoundsJobs.size(); ++i)
		{
			CombineBoundsJobItem& item = m_combineBoundsJobs[i];
			item.objectBounds = objectBounds;
			item.boundsOffset = offset;
			item.boundsCount = min(operationsPerJob, count - offset);
			item.combinedBounds = AABB::createEmpty();
			offset += item.boundsCount;

		}


		for (size_t i = 0; i < numberOfJobs; ++i)
		{
			deps[i] = threadPool->submit(combineBoundsJob, &m_combineBoundsJobs[i]);
		}

		return threadPool->submit(combineBoundsFinalJob, this, deps.data(), numberOfJobs);
	}

	void RaytraceCommonResources::updateSamples(size_t sampleOffset)
	{
		MathUtils::generateSobolSequence(NUMBER_OF_RANDOM_SAMPLES, NUMBER_OF_RANDOM_SAMPLE_DIMENSIONS,  m_randomSamples.getData()->samples, (uint32_t)sampleOffset);
		m_randomSamples.flush();
	}
}