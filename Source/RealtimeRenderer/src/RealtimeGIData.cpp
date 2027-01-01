#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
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
	}

	bool RealtimeGIData::Inputs::operator==(const Inputs& o) const
	{
		return viewVersion == o.viewVersion
			&& meshVersion == o.meshVersion
			&& materialVersion == o.materialVersion
			&& renderObjectVersion == o.renderObjectVersion
			&& lightVersion == o.lightVersion
			&& environment == o.environment
			&& environmentIntensity == o.environmentIntensity
			&& ambient == o.ambient
			&& lightCutoff == o.lightCutoff
			&& cacheCellScale == o.cacheCellScale
			&& probeSpacing == o.probeSpacing
			&& mode == o.mode
			&& referencePaths == o.referencePaths
			&& referenceEnvironment == o.referenceEnvironment;
	}

	RealtimeGIData::RealtimeGIData()
		:m_renderer(nullptr),
		m_sceneResources(nullptr),
		m_lightData(nullptr),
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
		Inputs inputs;
		inputs.viewVersion = m_renderer->getViewVersion();
		inputs.meshVersion = m_renderer->getMeshManager().getVersion();
		inputs.materialVersion = m_renderer->getMaterialManager().getVersion();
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
		return inputs;
	}

	JobHandle RealtimeGIData::update(JobScheduler& jobs)
	{
		if (!m_supported && !m_warnedUnsupported && m_modeVar.get() != GI_MODE_OFF)
		{
			YAPT_LOG_WARNING("%s has no effect, the device does not support ray queries in compute shaders", RVARNAME_REALTIME_GI_MODE);
			m_warnedUnsupported = true;
		}

		const Inputs inputs = gatherInputs();
		const RealtimeFrameHistory& history = m_sceneResources->getFrameHistory();
		m_visibleSurfacesChanged = !history.isValid() || history.haveSurfacesMoved() || inputs.viewVersion != m_lastInputs.viewVersion
			|| inputs.meshVersion != m_lastInputs.meshVersion || inputs.renderObjectVersion != m_lastInputs.renderObjectVersion;
		m_changed = m_visibleSurfacesChanged || !(inputs == m_lastInputs);
		if (m_changed)
		{
			m_averagedFrames = 0;
		}
		m_lastInputs = inputs;
		m_running = inputs.mode != GI_MODE_OFF && m_averagedFrames < (uint32_t)m_settleFramesVar.get();

		JobHandle lightTreeJobs = {};
		if (inputs.mode != GI_MODE_OFF)
		{
			lightTreeJobs = m_lightTree.update(jobs);
		}
		updateConstants(inputs);
		if (m_running)
		{
			++m_averagedFrames;
			++m_frame;
		}
		return lightTreeJobs;
	}

	void RealtimeGIData::updateConstants(const Inputs& inputs)
	{
		GIConstants* constants = m_constants.getData();
		constants->mode = inputs.mode;
		constants->unchangedFrames = m_averagedFrames;
		constants->referencePaths = inputs.referencePaths;
		constants->referenceUsesAveragedEnvironment = inputs.referenceEnvironment;
		constants->punctualLightCount = m_lightTree.getPunctualLightCount();
		constants->directionalLightCount = m_lightTree.getDirectionalLightCount();
		constants->emitterCount = m_lightTree.getEmitterCount();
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
		if (inputs.environment != nullptr)
		{
			constants->environmentType = inputs.environment->getDesc().dimension == ResourceDimension::TEXTURE_CUBEMAP ? GI_ENVIRONMENT_CUBE : GI_ENVIRONMENT_LONGLAT;
			constants->environmentTexture = static_cast<const TextureImpl*>(inputs.environment)->getBindlessResourceArrayIndex();
		}
		m_constants.flush();
	}
}
