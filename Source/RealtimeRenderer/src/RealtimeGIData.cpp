#include <RealtimeRenderer/RealtimeGIData.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/TextureImpl.h>
#include <Common/Logger.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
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
			&& mode == o.mode
			&& referencePaths == o.referencePaths;
	}

	RealtimeGIData::RealtimeGIData()
		:m_renderer(nullptr),
		m_sceneResources(nullptr),
		m_lightData(nullptr),
		m_supported(false),
		m_warnedUnsupported(false),
		m_running(false),
		m_averagedFrames(0),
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

		CRendererConfiguration& config = renderer->getConcreteRendererConfiguration();
		m_modeVar = config.getOptionsVariable(RVARNAME_REALTIME_GI_MODE);
		m_settleFramesVar = config.getIntVariable(RVARNAME_REALTIME_GI_SETTLE_FRAMES);
		m_referencePathsVar = config.getIntVariable(RVARNAME_REALTIME_DEBUG_GI_REFERENCE_PATHS);
		m_environmentVar = config.getTextureVariable(RVARNAME_SKYBOX);
		m_environmentIntensityVar = config.getFloatVariable(RVARNAME_ENV_INTENSITY_SCALE);
		m_ambientVar = config.getFloatVariable(RVARNAME_REALTIME_LIGHTING_AMBIENT);
		m_lightCutoffVar = config.getFloatVariable(RVARNAME_REALTIME_LIGHTS_LUMINANCE_CUTOFF);
	}

	uint32_t RealtimeGIData::getMode() const
	{
		return m_supported ? m_modeVar.get() : GI_MODE_OFF;
	}

	RealtimeGIData::Inputs RealtimeGIData::gatherInputs() const
	{
		Inputs inputs;
		inputs.viewVersion = m_renderer->getViewVersion();
		inputs.meshVersion = m_renderer->getMeshManager().getVersion();
		inputs.materialVersion = m_renderer->getMaterialManager().getVersion();
		inputs.renderObjectVersion = m_renderer->getRenderObjectManager().getVersion();
		inputs.lightVersion = m_renderer->getLightManager()->getPunctualLightVersion();
		inputs.environment = m_environmentVar.get();
		inputs.environmentIntensity = m_environmentIntensityVar.get();
		inputs.ambient = m_ambientVar.get();
		inputs.lightCutoff = m_lightCutoffVar.get();
		inputs.mode = getMode();
		inputs.referencePaths = (uint32_t)m_referencePathsVar.get();
		return inputs;
	}

	void RealtimeGIData::update()
	{
		if (!m_supported && !m_warnedUnsupported && m_modeVar.get() != GI_MODE_OFF)
		{
			YAPT_LOG_WARNING("%s has no effect, the device does not support ray queries in compute shaders", RVARNAME_REALTIME_GI_MODE);
			m_warnedUnsupported = true;
		}

		const Inputs inputs = gatherInputs();
		const RealtimeFrameHistory& history = m_sceneResources->getFrameHistory();
		if (!history.isValid() || history.haveSurfacesMoved() || !(inputs == m_lastInputs))
		{
			m_averagedFrames = 0;
		}
		m_lastInputs = inputs;
		m_running = inputs.mode != GI_MODE_OFF && m_averagedFrames < (uint32_t)m_settleFramesVar.get();

		updateConstants(inputs);
		if (m_running)
		{
			++m_averagedFrames;
		}
	}

	void RealtimeGIData::updateConstants(const Inputs& inputs)
	{
		GIConstants* constants = m_constants.getData();
		constants->mode = inputs.mode;
		constants->unchangedFrames = m_averagedFrames;
		constants->lightCount = m_lightData->getLightCount();
		constants->referencePaths = inputs.referencePaths;
		constants->environmentType = GI_ENVIRONMENT_NONE;
		constants->environmentTexture = 0;
		constants->environmentIntensity = inputs.environmentIntensity;
		constants->ambient = inputs.ambient;
		if (inputs.environment != nullptr)
		{
			const ResourceDimension dimension = inputs.environment->getDesc().dimension;
			if (dimension == ResourceDimension::TEXTURE_CUBEMAP || dimension == ResourceDimension::TEXTURE_2D)
			{
				constants->environmentType = dimension == ResourceDimension::TEXTURE_CUBEMAP ? GI_ENVIRONMENT_CUBE : GI_ENVIRONMENT_LONGLAT;
				constants->environmentTexture = static_cast<const TextureImpl*>(inputs.environment)->getBindlessResourceArrayIndex();
			}
		}
		m_constants.flush();
	}
}
