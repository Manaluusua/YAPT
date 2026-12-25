#ifndef MATERIAL_COLOR_RGB_HLSL_INCL
#define MATERIAL_COLOR_RGB_HLSL_INCL

//RGB color type of the material evaluation (materials/materialEvaluation.hlsl)
typedef float3 MaterialColor;
#define MATERIAL_COLOR_CHANNEL_COUNT 3

MaterialColor makeMaterialColor(float v)
{
	return float3(v, v, v);
}

void setMaterialColorChannel(inout MaterialColor c, uint channel, float v)
{
	c[channel] = v;
}

float4 materialColorToFloat4(MaterialColor c)
{
	return float4(c, 0.f);
}

MaterialColor materialColorFromFloat4(float4 v)
{
	return v.rgb;
}

//nm, one per channel
float4 getMaterialWavelengths()
{
	return float4(630.f, 532.f, 465.f, 465.f);
}

float getHeroSpectralLambda()
{
	return 589.f;
}

#endif
