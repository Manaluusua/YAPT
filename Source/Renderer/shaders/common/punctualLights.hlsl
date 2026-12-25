#ifndef PUNCTUAL_LIGHTS_HLSL_INCL
#define PUNCTUAL_LIGHTS_HLSL_INCL

//relative intensity of a spot light at cosTheta from its axis, cone half angle cosines
float spotFalloff(float cosTheta, float cosInner, float cosOuter)
{
	if (cosInner <= cosOuter)
	{
		return cosTheta >= cosOuter ? 1.f : 0.f;
	}
	return smoothstep(cosOuter, cosInner, cosTheta);
}

//fades a light smoothly to zero at range, keeping it close to 1 well inside it
float rangeWindow(float distance, float range)
{
	float x = distance / range;
	float x2 = x * x;
	float w = saturate(1.f - x2 * x2);
	return w * w;
}

#endif
