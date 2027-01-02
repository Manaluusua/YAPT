#ifndef REALTIME_MOTION_COLOR_HLSL_INCL
#define REALTIME_MOTION_COLOR_HLSL_INCL

#include "common/commonMath.hlsl"

//black only if it is exactly 0. Otherwise the hue is the direction and the brightness the length, from 0.15 at 0.01 pixels to 1 at 100 pixels
float3 motionToColor(float2 motion)
{
	if (all(motion == 0.f))
	{
		return 0.f;
	}
	float hue = atan2(motion.y, motion.x) / (2.f * PI) + 0.5f;
	float brightness = lerp(0.15f, 1.f, saturate(log10(length(motion)) * 0.25f + 0.5f));
	return saturate(abs(frac(hue + float3(0.f, 2.f, 1.f) / 3.f) * 6.f - 3.f) - 1.f) * brightness;
}

#endif
