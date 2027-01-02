#ifndef COMMON_MATH_HLSL_INCL
#define COMMON_MATH_HLSL_INCL
#include "common.hlsl"

#define PI 3.14159265f
#define INVPI 0.31830988f
#define PI_OVER_2 1.57079633f
#define PI_OVER_4 0.785398163f

float sqr(float x)
{
    return x * x;
}

float3 refr(float etaR, float3 wm, float3 wo)
{
	float c = dot(wm, wo);
	float temp = 1 + etaR * (sqr(c) - 1.f);
	if(temp < 0) //TIR
	{
		return 0.f;
	}
	
	temp = etaR * c - sign(wo.y) * sqrt(temp);
	return normalize(temp * wm - etaR * wo);
}



float jReflection(float3 wi, float3 wm)
{
	return safeDiv(1.f, 4 * saturate(dot(wi,wm)));
}


float jRefraction(float eta, float3 wo, float3 wm, float3 wi)
{
	float dotMO = dot(wo, wm);
	float dotMI = dot(wi, wm);
	
	float denom = sqr(dotMO / eta + dotMI);
    return safeDiv(abs(dotMI), denom);
}



float calculateTransmittance(float distance, float absorption)
{
	return exp(-absorption * distance);
}

bool onSameHemisphere(float3 referenceDir, float3 dir)
{
	return referenceDir.y * dir.y >= 0;
}

float3 forceSameHemisphere(float3 referenceDir, float3 dir)
{
	return onSameHemisphere(referenceDir, dir) ? dir : -dir;
}

float2 sampleConcentricDisk(float2 u)
{
	float2 unitSquare = 2.f * u - float2(1, 1);

	if (unitSquare.x == 0 && unitSquare.y == 0)
		return float2(0, 0);

	float theta, r;
	if (abs(unitSquare.x) > abs(unitSquare.y)) {
		r = unitSquare.x;
		theta = PI_OVER_4 * (unitSquare.y / unitSquare.x);
	}
	else {
		r = unitSquare.y;
		theta = PI_OVER_2 - PI_OVER_4 * (unitSquare.x / unitSquare.y);
	}

	float cosTheta;
	float sinTheta;
	sincos(theta, sinTheta, cosTheta);

	return r * float2(cosTheta, sinTheta);
}


void constructVectorBase(float3 v, out float3 v2Out, out float3 v3Out) {
	if (abs(v.x) > abs(v.y))
		v2Out = float3(-v.z, 0, v.x) / sqrt(v.x * v.x + v.z * v.z);
	else
		v2Out = float3(0, v.z, -v.y) / sqrt(v.y * v.y + v.z * v.z);
	v3Out = cross(v, v2Out);
}

//A half float next to the value, by chance such that it is right on average. Otherwise small changes would get lost, and an average would never
//arrive at its value
float3 roundToHalf(float3 value, float random)
{
	return asfloat((asuint(value) + (uint)(random * 0x2000)) & ~0x1FFFu);
}

//octahedral mapping of a unit vector to [-1, 1]^2
float2 encodeOctahedral(float3 n)
{
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    float2 p = n.xy;
    if (n.z < 0.f)
    {
        float2 s = float2(p.x >= 0.f ? 1.f : -1.f, p.y >= 0.f ? 1.f : -1.f);
        p = (1.f - abs(p.yx)) * s;
    }
    return p;
}

float3 decodeOctahedral(float2 p)
{
    float3 n = float3(p, 1.f - abs(p.x) - abs(p.y));
    if (n.z < 0.f)
    {
        float2 s = float2(n.x >= 0.f ? 1.f : -1.f, n.y >= 0.f ? 1.f : -1.f);
        n.xy = (1.f - abs(n.yx)) * s;
    }
    return normalize(n);
}

float3 makeOrthogonal(in float3 orthogonalTo, in float3 v)
{
    return normalize(v - orthogonalTo * (dot(orthogonalTo, v)));
}

float3x3 constructBasisTransform(in float3 n, float3 t)
{
    t = makeOrthogonal(n, t);
    float3 b = cross(t, n);
    return float3x3(t, n, b);
}

float gaussian(float x, float sigma)
{
    return exp(-(x * x) / (2.0 * sigma * sigma));
}

float gaussian(float2 xy, float sigma)
{
    float denom = 1.f / (2.0 * sigma * sigma);
    float x2 = xy.x * xy.x;
    float y2 = xy.y * xy.y;
    return exp(-(x2 + y2) * denom);
}

float2 cartesianToSpherical(float3 v)
{
    v = normalize(v);
    float theta = atan2(v.z, v.x);
    float phi = acos(clamp(v.y, -1.0, 1.0));

    return float2(theta, phi);
}

#endif