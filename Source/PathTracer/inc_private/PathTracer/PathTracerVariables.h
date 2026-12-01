#pragma once

#define RVARNAME_CAMERA_APERTURE_RADIUS "Camera.ApertureRadius"
#define RVARNAME_CAMERA_FOCUS_DISTANCE "Camera.FocusDistance"

#define RVARNAME_REGULARIZE_AFTER_VERTICES "Firefly.RegularizeAfterVertices"
#define RVARNAME_FIREFLY_CLAMP_SCALE "Firefly.FireflyClampScale"
#define RVARNAME_FIREFLY_CLAMP_RELAX_POWER "Firefly.FireflyClampRelaxPower"
#define RVARNAME_KILL_NAN_SAMPLES "Firefly.KillNaNSamples"

#define RVARNAME_DENOISE_MODE "Denoise.Mode"
#define RVARNAME_DENOISE_DEPTH_SIGMA_SCALE "Denoise.DepthSigmaScale"
#define RVARNAME_DENOISE_NORMAL_SIGMA "Denoise.NormalSigma"
#define RVARNAME_DENOISE_MATERIAL_DIFFERENCE_SIGMA "Denoise.MaterialDiffSigma"
#define RVARNAME_DENOISE_COLOR_DIFFERENCE_SIGMA "Denoise.ColorDiffSigma"
#define RVARNAME_DENOISE_FEATURE_VARIANCE_SCALE "Denoise.FeatureVarianceScale"
#define RVARNAME_DENOISE_FEATURE_PREFILTER "Denoise.FeaturePrefilter"

#define RVARNAME_DEBUG_BDPT_LIGHTPATHNODES "_DEBUG.BDPT.EffectiveLightPathNodes"
#define RVARNAME_DEBUG_BDPT_CAMERAPATHNODES "_DEBUG.BDPT.EffectiveCameraPathNodes"

namespace YAPT
{
	class CRendererConfiguration;
	void registerPathTracerVariables(CRendererConfiguration& config);
}
