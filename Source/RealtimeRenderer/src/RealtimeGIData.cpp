#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/TextureImpl.h>
#include <Common/Logger.h>

namespace YAPT
{
	namespace
	{
		//Realtime.GI.Probes.Spacing AUTO: larger from this many rows on, which looks about the same from the same distance
		const int32_t LARGE_SPACING_ROWS = 1400;

		//How long the averages around a change keep only their newest update. Light that surfaces give to each other is gone after a few rounds
		const uint32_t MIN_CHANGE_FRAMES = 24;
		const uint32_t MIN_CHANGE_ROUNDS = 3;

		//what reflections depend on in addition, without the variables that only change when something is calculated
		const char* const REFLECTION_OPTIONS[] = { RVARNAME_REALTIME_REFLECTIONS_RESOLUTION, RVARNAME_REALTIME_DEBUG_REFLECTIONS_REUSE_RAYS, RVARNAME_REALTIME_DEBUG_REFLECTIONS_HISTORY,
			RVARNAME_REALTIME_SUBSURFACE_ENABLE, RVARNAME_REALTIME_SHADOWS_ENABLE };
		const char* const REFLECTION_INTS[] = { RVARNAME_REALTIME_SUBSURFACE_SAMPLE_COUNT, RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_CLIPMAP_LEVELS, RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_TILES_PER_AXIS,
			RVARNAME_REALTIME_SHADOWS_MAX_POOL_SLICES };
		const char* const REFLECTION_FLOATS[] = { RVARNAME_REALTIME_REFLECTIONS_MAX_ROUGHNESS, RVARNAME_REALTIME_REFLECTIONS_THICKNESS, RVARNAME_REALTIME_SHADOWS_RESOLUTION_SCALE,
			RVARNAME_REALTIME_SHADOWS_LOCAL_TILE_WORLD_SIZE, RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_FIRST_LEVEL_EXTENT, RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_DEPTH_RANGE,
			RVARNAME_REALTIME_SHADOWS_CONSTANT_BIAS, RVARNAME_REALTIME_SHADOWS_DIRECTIONAL_SLOPE_BIAS, RVARNAME_REALTIME_SHADOWS_LOCAL_SLOPE_BIAS, RVARNAME_REALTIME_SHADOWS_NORMAL_BIAS };

		//0 for views that leave the lit color and the passes of the reflections as they are
		uint32_t getViewOfReflections(uint32_t debugView)
		{
			switch (debugView)
			{
			case REALTIME_DEBUG_VIEW_OPTION_LIGHT_COUNT:
			case REALTIME_DEBUG_VIEW_OPTION_SHADOW_TILES:
			case REALTIME_DEBUG_VIEW_OPTION_SHADOW_ATLAS:
			case REALTIME_DEBUG_VIEW_OPTION_SHADOW_FACTOR:
			case REALTIME_DEBUG_VIEW_OPTION_DIFFUSE_LIGHTING:
			case REALTIME_DEBUG_VIEW_OPTION_SPECULAR:
			case REALTIME_DEBUG_VIEW_OPTION_FROXEL_LIGHTS:
			case REALTIME_DEBUG_VIEW_OPTION_REFLECTION_HISTORY:
				return debugView;
			default:
				return 0;
			}
		}
	}

	const char* RealtimeGIData::Inputs::findDifference(const Inputs& o) const
	{
		if (mode != o.mode) return "the mode";
		if (viewVersion != o.viewVersion) return "the camera";
		if (meshVersion != o.meshVersion) return "meshes";
		if (renderObjectVersion != o.renderObjectVersion) return "render objects";
		if (materialVersion != o.materialVersion) return "materials";
		if (textureVersion != o.textureVersion) return "textures";
		if (lightVersion != o.lightVersion) return "lights";
		if (environment != o.environment || environmentIntensity != o.environmentIntensity || ambient != o.ambient) return "the environment";
		if (lightCutoff != o.lightCutoff || cacheCellScale != o.cacheCellScale || probeSpacing != o.probeSpacing
			|| referencePaths != o.referencePaths || referenceEnvironment != o.referenceEnvironment) return "settings";
		//nothing else needs to run again when they are switched off
		if (usesReflections != 0 && (usesReflections != o.usesReflections || debugView != o.debugView
			|| memcmp(reflectionSettings, o.reflectionSettings, sizeof(reflectionSettings)) != 0)) return "reflections";
		return nullptr;
	}

	RealtimeGIData::RealtimeGIData()
		:m_renderer(nullptr),
		m_sceneResources(nullptr),
		m_lightData(nullptr),
		m_changeInputs{},
		m_supported(false),
		m_warnedUnsupported(false),
		m_running(false),
		m_changed(true),
		m_visibleSurfacesChanged(true),
		m_averagedFrames(0),
		m_frame(1),
		m_lastInputs{}
	{

	}

	void RealtimeGIData::init(CRenderer* renderer, RenderResourcesPool* pipelineLifetimeResources, const RealtimeSceneResources* sceneResources, const RealtimeLightData* lightData)
	{
		m_renderer = renderer;
		m_sceneResources = sceneResources;
		m_lightData = lightData;
		m_supported = Gfx::isInlineRaytracingSupported(renderer->getGfxHandle());
		m_constants.init(pipelineLifetimeResources, "GIConstants");
		m_lightTree.init(renderer, sceneResources, lightData);

		CRendererConfiguration& config = renderer->getConcreteRendererConfiguration();
		m_modeVar = config.getOptionsVariable(RVARNAME_REALTIME_GI_MODE);
		m_settleFramesVar = config.getIntVariable(RVARNAME_REALTIME_GI_SETTLE_FRAMES);
		m_referencePathsVar = config.getIntVariable(RVARNAME_REALTIME_DEBUG_GI_REFERENCE_PATHS);
		m_referenceEnvironmentVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_GI_REFERENCE_ENVIRONMENT);
		m_environmentVar = config.getTextureVariable(RVARNAME_SKYBOX);
		m_environmentIntensityVar = config.getFloatVariable(RVARNAME_ENV_INTENSITY_SCALE);
		m_ambientVar = config.getFloatVariable(RVARNAME_REALTIME_LIGHTING_AMBIENT);
		m_lightCutoffVar = config.getFloatVariable(RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF);
		m_cacheCellScaleVar = config.getFloatVariable(RVARNAME_REALTIME_GI_CACHE_CELL_SCALE);
		m_cacheUpdateBudgetVar = config.getIntVariable(RVARNAME_REALTIME_GI_CACHE_UPDATE_BUDGET);
		m_renderResolutionVar = config.getIntVariable(RVARNAME_RENDER_RESOLUTION);
		m_probeSpacingVar = config.getOptionsVariable(RVARNAME_REALTIME_GI_PROBES_SPACING);
		m_probeAreaSizeVar = config.getIntVariable(RVARNAME_REALTIME_GI_PROBES_AREA_SIZE);
		m_probeUpdateBudgetVar = config.getIntVariable(RVARNAME_REALTIME_GI_PROBES_UPDATE_BUDGET);
		m_logStatsVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_GI_LOG_STATS);
		m_screenTraceVar = config.getOptionsVariable(RVARNAME_REALTIME_REFLECTIONS_SCREEN_TRACE);
		m_rayTracedReflectionsVar = config.getOptionsVariable(RVARNAME_REALTIME_REFLECTIONS_RAY_TRACING);
		m_debugViewVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_VIEW);
		m_logReflectionStatsVar = config.getOptionsVariable(RVARNAME_REALTIME_DEBUG_REFLECTIONS_LOG_STATS);

		static_assert(countOf(REFLECTION_OPTIONS) + countOf(REFLECTION_INTS) + countOf(REFLECTION_FLOATS) <= MAX_REFLECTION_SETTINGS, "MAX_REFLECTION_SETTINGS is too small");
		for (const char* name : REFLECTION_OPTIONS) m_reflectionSettings.push_back(config.getOptionsVariable(name).value);
		for (const char* name : REFLECTION_INTS) m_reflectionSettings.push_back(config.getIntVariable(name).value);
		for (const char* name : REFLECTION_FLOATS) m_reflectionSettings.push_back(config.getFloatVariable(name).value);
	}

	void RealtimeGIData::shutdown()
	{
		m_lightTree.shutdown();
	}

	uint32_t RealtimeGIData::getMode() const
	{
		return m_supported ? m_modeVar.get() : GI_MODE_OFF;
	}

	uint32_t RealtimeGIData::getProbeSpacing() const
	{
		const int32_t option = m_probeSpacingVar.get();
		if (option == 0)
		{
			return m_renderResolutionVar.getVec<ivec2p>().y < LARGE_SPACING_ROWS ? 8 : 16;
		}
		return 2u << option;
	}

	uint32_t RealtimeGIData::getProbeAreaTiles() const
	{
		uint32_t tiles = GI_PROBE_MAX_AREA_TILES;
		while (tiles > 1 && tiles * getProbeSpacing() > (uint32_t)m_probeAreaSizeVar.get())
		{
			tiles /= 2;
		}
		return tiles;
	}

	uint32_t RealtimeGIData::getProbeUpdateBudget() const
	{
		const uint32_t budget = (uint32_t)m_probeUpdateBudgetVar.get();
		return budget > 0 ? glm::max(budget, (uint32_t)GI_PROBE_MIN_UPDATE_BUDGET) : 0;
	}

	const Texture* RealtimeGIData::getEnvironment() const
	{
		const Texture* environment = m_environmentVar.get();
		if (environment == nullptr)
		{
			return nullptr;
		}
		const ResourceDimension dimension = environment->getDesc().dimension;
		return dimension == ResourceDimension::TEXTURE_CUBEMAP || dimension == ResourceDimension::TEXTURE_2D ? environment : nullptr;
	}

	bool RealtimeGIData::hasHistory() const
	{
		return m_sceneResources->getFrameHistory().isValid();
	}

	RealtimeGIData::Inputs RealtimeGIData::gatherInputs() const
	{
		Inputs inputs = {};
		inputs.viewVersion = m_renderer->getViewVersion();
		inputs.meshVersion = m_renderer->getMeshManager().getVersion();
		inputs.materialVersion = m_renderer->getMaterialManager().getVersion();
		inputs.textureVersion = m_renderer->getTextureManager()->getUploadVersion();
		inputs.renderObjectVersion = m_renderer->getRenderObjectManager().getVersion();
		inputs.lightVersion = m_renderer->getLightManager()->getPunctualLightVersion();
		inputs.environment = getEnvironment();
		inputs.environmentIntensity = m_environmentIntensityVar.get();
		inputs.ambient = m_ambientVar.get();
		inputs.lightCutoff = m_lightCutoffVar.get();
		inputs.cacheCellScale = m_cacheCellScaleVar.get();
		inputs.probeSpacing = getProbeSpacing();
		inputs.mode = getMode();
		inputs.referencePaths = (uint32_t)m_referencePathsVar.get();
		inputs.referenceEnvironment = m_referenceEnvironmentVar.get();
		if (usesReflections())
		{
			inputs.usesReflections = (usesScreenTracedReflections() ? 1u : 0u) | (usesRayTracedReflections() ? 2u : 0u);
			inputs.debugView = getViewOfReflections(m_debugViewVar.get());
			for (size_t i = 0; i < m_reflectionSettings.size(); ++i)
			{
				memcpy(&inputs.reflectionSettings[i], m_reflectionSettings[i], sizeof(uint32_t));
			}
		}
		return inputs;
	}

	const char* RealtimeGIData::findChange(const Inputs& inputs) const
	{
		const RealtimeFrameHistory& history = m_sceneResources->getFrameHistory();
		if (!history.isValid()) return history.getInvalidReason();
		const char* difference = inputs.findDifference(m_lastInputs);
		return difference == nullptr && history.haveSurfacesMoved() ? "poses" : difference;
	}

	JobHandle RealtimeGIData::update(JobScheduler& jobs)
	{
		if (!m_supported && !m_warnedUnsupported && (m_modeVar.get() != GI_MODE_OFF || m_rayTracedReflectionsVar.get() != 0))
		{
			YAPT_LOG_WARNING("%s and %s have no effect, the device does not support ray queries in compute shaders", RVARNAME_REALTIME_GI_MODE, RVARNAME_REALTIME_REFLECTIONS_RAY_TRACING);
			m_warnedUnsupported = true;
		}

		const Inputs inputs = gatherInputs();
		const RealtimeFrameHistory& history = m_sceneResources->getFrameHistory();
		m_visibleSurfacesChanged = !history.isValid() || history.haveSurfacesMoved() || inputs.viewVersion != m_lastInputs.viewVersion
			|| inputs.meshVersion != m_lastInputs.meshVersion || inputs.renderObjectVersion != m_lastInputs.renderObjectVersion;
		const char* change = findChange(inputs);
		m_changed = change != nullptr;
		if (m_changed)
		{
			m_averagedFrames = 0;
		}
		m_lastInputs = inputs;
		const bool wasRunning = m_running;
		const bool isUsed = inputs.mode != GI_MODE_OFF || inputs.usesReflections != 0;
		m_running = isUsed && m_averagedFrames < (uint32_t)m_settleFramesVar.get();
		if (isUsed && m_running != wasRunning)
		{
			logRunning(inputs, change);
		}

		JobHandle uploaded = {};
		updateConstants(inputs);
		if (inputs.mode != GI_MODE_OFF)
		{
			const JobHandle lightTreeJobs = m_lightTree.update(jobs);
			prepareChanges(inputs);
			uploaded = jobs.submit([](void* usrData) { static_cast<RealtimeGIData*>(usrData)->uploadConstants(); }, this, &lightTreeJobs, 1);
		}
		else
		{
			m_changes.reset();
			m_constants.flush();
		}
		if (m_running)
		{
			++m_averagedFrames;
			++m_frame;
		}
		return uploaded;
	}

	void RealtimeGIData::logRunning(const Inputs& inputs, const char* change) const
	{
		const bool hasGI = inputs.mode != GI_MODE_OFF;
		if ((!hasGI || m_logStatsVar.get() == 0) && (inputs.usesReflections == 0 || m_logReflectionStatsVar.get() == 0))
		{
			return;
		}
		const char* name = hasGI ? "GI" : "reflections";
		if (m_running)
		{
			YAPT_LOG_DEBUG("Realtime %s: runs again from frame %u on (%s)", name, m_frame, change != nullptr ? change : "more frames to average");
		}
		else
		{
			YAPT_LOG_DEBUG("Realtime %s: stopped after %u frames without a change", name, m_averagedFrames);
		}
	}

	uint32_t RealtimeGIData::getChangeDuration() const
	{
		uint32_t framesPerRound = 1;
		if (usesProbes() && getProbeUpdateBudget() > 0)
		{
			const ivec2p resolution = m_renderResolutionVar.getVec<ivec2p>();
			const uint32_t spacing = getProbeSpacing();
			const uint32_t tileCount = ((uint32_t)resolution.x + spacing - 1) / spacing * (((uint32_t)resolution.y + spacing - 1) / spacing);
			framesPerRound = (tileCount + getProbeUpdateBudget() - 1) / getProbeUpdateBudget();
		}
		return glm::max(MIN_CHANGE_FRAMES, MIN_CHANGE_ROUNDS * framesPerRound);
	}

	void RealtimeGIData::prepareChanges(const Inputs& inputs)
	{
		const Vector<AABB>& objectBounds = m_sceneResources->getReplacedObjectBounds();
		const GIConstants* constants = m_constants.getData();
		const float brightness = inputs.environment != nullptr ? inputs.environmentIntensity : inputs.ambient;
		const vec3p noDirection = vec3p(1.f, 0.f, 0.f);
		m_changeInputs.frame = m_frame;
		m_changeInputs.durationInFrames = getChangeDuration();
		m_changeInputs.environment = { 0, vec3p(0.f), brightness > 0.f ? RealtimeGIChanges::EVERYWHERE : 0.f, vec3p(brightness), { noDirection, noDirection },
			constants->environmentTexture * 4 + constants->environmentType };
		m_changeInputs.lights = m_renderer->getLightManager();
		m_changeInputs.lightData = m_lightData;
		m_changeInputs.lightTree = &m_lightTree;
		m_changeInputs.objectBounds = objectBounds.data();
		m_changeInputs.objectCount = objectBounds.size();
	}

	//a job behind those of the light trees
	void RealtimeGIData::uploadConstants()
	{
		m_changes.update(m_changeInputs);
		GIConstants* constants = m_constants.getData();
		constants->punctualLightCount = m_lightTree.getPunctualLightCount();
		constants->directionalLightCount = m_lightTree.getDirectionalLightCount();
		constants->emitterCount = m_lightTree.getEmitterCount();
		constants->changeCount = m_changes.getSphereCount();
		for (uint32_t i = 0; i < constants->changeCount; ++i)
		{
			constants->changes[i] = m_changes.getSphere(i);
		}
		m_constants.flush();
		if (m_logStatsVar.get() != 0 && m_changes.getNewChangeCount() > 0)
		{
			YAPT_LOG_DEBUG("Realtime GI: light changed in frame %u, %u new changes, %u spheres", m_changeInputs.frame, m_changes.getNewChangeCount(), constants->changeCount);
		}
	}

	void RealtimeGIData::updateConstants(const Inputs& inputs)
	{
		GIConstants* constants = m_constants.getData();
		constants->mode = inputs.mode;
		constants->unchangedFrames = m_averagedFrames;
		constants->referencePaths = inputs.referencePaths;
		constants->referenceUsesAveragedEnvironment = inputs.referenceEnvironment;
		constants->environmentType = GI_ENVIRONMENT_NONE;
		constants->environmentTexture = 0;
		constants->environmentIntensity = inputs.environmentIntensity;
		constants->ambient = inputs.ambient;
		constants->frame = m_frame;
		//two runs that end with the same scene settle to nearly the same image. While something changes the count stays at 0
		constants->randomSeed = m_averagedFrames > 0 ? m_averagedFrames : m_frame;
		constants->cacheCellScale = inputs.cacheCellScale;
		constants->cacheUpdateBudget = m_cacheUpdateBudgetVar.get() > 0 ? (uint32_t)m_cacheUpdateBudgetVar.get() : ~0u;
		constants->probeSpacing = inputs.probeSpacing;
		constants->probeAreaTiles = getProbeAreaTiles();
		constants->changeCount = 0;
		if (inputs.environment != nullptr)
		{
			constants->environmentType = inputs.environment->getDesc().dimension == ResourceDimension::TEXTURE_CUBEMAP ? GI_ENVIRONMENT_CUBE : GI_ENVIRONMENT_LONGLAT;
			constants->environmentTexture = static_cast<const TextureImpl*>(inputs.environment)->getBindlessResourceArrayIndex();
		}
	}
}
