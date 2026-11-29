#include <Renderer/Shared/RenderPipeline/PathTracer/PathTracerVariables.h>
#include <Renderer/Shared/CRendererConfiguration.h>
#include <Math/Math.h>

namespace YAPT
{
	void registerPathTracerVariables(CRendererConfiguration& config)
	{
		const char* const offOn[] = { "OFF", "ON" };

		const char* const denoiseModes[] = { "OFF", "ON", "DEBUG_MAT_PARAMS", "DEBUG_VARIANCE", "DEBUG_SHOW_SAMPLE_SOURCES", "DEBUG_FEATURE_VARIANCE" };
		config.registerOptions(RVARNAME_DENOISE_MODE, 0, denoiseModes);
		//feature weights are exp(-|f_p - f_q|^2 / (sigma^2 + varianceScale * (Var_p + Var_q))), feature variance relaxes the weights in defocused regions
		config.registerFloat(RVARNAME_DENOISE_DEPTH_SIGMA_SCALE, 0.02f, 0.00001f, 10.f);
		config.registerFloat(RVARNAME_DENOISE_NORMAL_SIGMA, 0.06f, 0.00001f, 1000.f);
		config.registerFloat(RVARNAME_DENOISE_MATERIAL_DIFFERENCE_SIGMA, 0.05f, 0.00001f, 1000.f);
		config.registerFloat(RVARNAME_DENOISE_COLOR_DIFFERENCE_SIGMA, 3.f, 0.00001f, 1000.f);
		config.registerFloat(RVARNAME_DENOISE_FEATURE_VARIANCE_SCALE, 1.f, 0.f, 1000.f);
		config.registerOptions(RVARNAME_DENOISE_FEATURE_PREFILTER, 1, offOn);

		//thin lens, aperture radius 0 is a pinhole
		config.registerFloat(RVARNAME_CAMERA_APERTURE_RADIUS, 0.f, 0.f, 1000.f);
		config.registerFloat(RVARNAME_CAMERA_FOCUS_DISTANCE, 10.f, 0.001f, 1000000.f);

		config.registerInt(RVARNAME_REGULARIZE_AFTER_VERTICES, 8, 0, 64);
		config.registerFloat(RVARNAME_FIREFLY_CLAMP_SCALE, 12.f, 0.f, 100000.f);
		config.registerFloat(RVARNAME_FIREFLY_CLAMP_RELAX_POWER, 0.5f, 0.f, 4.f);
		config.registerOptions(RVARNAME_KILL_NAN_SAMPLES, 1, offOn);

		config.registerInt(RVARNAME_DEBUG_BDPT_LIGHTPATHNODES, ivec2p(0, 128), ivec2p(0, 0), ivec2p(99999999, 99999999));
		config.registerInt(RVARNAME_DEBUG_BDPT_CAMERAPATHNODES, ivec2p(0, 128), ivec2p(0, 0), ivec2p(99999999, 99999999));
	}
}
