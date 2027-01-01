#ifndef ENVIRONMENT_IMPORTANCE_HLSL_INCL
#define ENVIRONMENT_IMPORTANCE_HLSL_INCL

#include "common/commonMath.hlsl"
#include "environmentImportanceTypes.h"

//equal-area octahedral mapping (Clarberg 2008): every texel of the importance map covers the same solid angle.
//encodeOctahedral in commonMath.hlsl doesn't have this property

float3 decodeEqualAreaOctahedral(float2 uv)
{
    float2 p = uv * 2.f - 1.f;
    float2 a = abs(p);
    float signedDistance = 1.f - (a.x + a.y);
    float r = 1.f - abs(signedDistance);
    float phi = (r == 0.f ? 1.f : (a.y - a.x) / r + 1.f) * PI_OVER_4;

    float sinPhi, cosPhi;
    sincos(phi, sinPhi, cosPhi);
    float sinTheta = r * sqrt(max(0.f, 2.f - r * r));
    float z = 1.f - r * r;
    return float3(p.x >= 0.f ? cosPhi * sinTheta : -cosPhi * sinTheta,
        p.y >= 0.f ? sinPhi * sinTheta : -sinPhi * sinTheta,
        signedDistance >= 0.f ? z : -z);
}

float2 encodeEqualAreaOctahedral(float3 dir)
{
    float3 a = abs(dir);
    //sqrt(1 - a.z), without losing precision close to the poles
    float r = sqrt((a.x * a.x + a.y * a.y) / (1.f + a.z));
    float largest = max(a.x, a.y);
    float phi = largest > 0.f ? atan(min(a.x, a.y) / largest) * (2.f * INVPI) : 0.f;
    phi = a.x < a.y ? 1.f - phi : phi;

    float2 p = float2(r - phi * r, phi * r);
    if (dir.z < 0.f)
    {
        p = 1.f - p.yx;
    }
    p = float2(dir.x >= 0.f ? p.x : -p.x, dir.y >= 0.f ? p.y : -p.y);
    return p * 0.5f + 0.5f;
}

#ifndef ENVIRONMENT_IMPORTANCE_NO_SAMPLING

//average luminance of the sky in the directions of a texel, without the intensity scale. Every mip is the average of the finer one
Texture2D<float> g_environmentImportance : register(t27, space0);

float getEnvironmentAverageLuminance()
{
    return g_environmentImportance.Load(int3(0, 0, ENVIRONMENT_IMPORTANCE_MIPS - 1));
}

//density of sampleEnvironmentDirection per solid angle. toSkyWS points away from the scene
float pdfEnvironmentDirection(float3 toSkyWS)
{
    float average = getEnvironmentAverageLuminance();
    if (!(average > 0.f))
    {
        return INVPI * 0.25f;
    }
    uint2 texel = min(uint2(encodeEqualAreaOctahedral(toSkyWS) * ENVIRONMENT_IMPORTANCE_SIZE), ENVIRONMENT_IMPORTANCE_SIZE - 1);
    return g_environmentImportance.Load(int3(texel, 0)) / average * (INVPI * 0.25f);
}

//picks the second of two parts, and makes a new random number of what the choice left of the old one
bool pickSecond(float first, float second, inout float rand)
{
    const float ALMOST_ONE = 0.99999994f;
    float split = first / (first + second);
    bool isSecond = rand >= split;
    rand = min(isSecond ? (rand - split) / (1.f - split) : rand / split, ALMOST_ONE);
    return isSecond;
}

//direction towards the sky. Its density may differ from pdfEnvironmentDirection of the same direction, which can round to a neighbouring texel
float3 sampleEnvironmentDirection(float2 rand, out float pdf)
{
    float average = getEnvironmentAverageLuminance();
    if (!(average > 0.f))
    {
        pdf = INVPI * 0.25f;
        return decodeEqualAreaOctahedral(rand);
    }

    uint2 texel = 0;
    float value = average;
    for (int mip = ENVIRONMENT_IMPORTANCE_MIPS - 2; mip >= 0; --mip)
    {
        texel *= 2;
        float2 top = float2(g_environmentImportance.Load(int3(texel, mip)), g_environmentImportance.Load(int3(texel + uint2(1, 0), mip)));
        float2 bottom = float2(g_environmentImportance.Load(int3(texel + uint2(0, 1), mip)), g_environmentImportance.Load(int3(texel + uint2(1, 1), mip)));
        bool isBottom = pickSecond(top.x + top.y, bottom.x + bottom.y, rand.y);
        float2 row = isBottom ? bottom : top;
        bool isRight = pickSecond(row.x, row.y, rand.x);
        value = isRight ? row.y : row.x;
        texel += uint2(isRight ? 1 : 0, isBottom ? 1 : 0);
    }
    pdf = value / average * (INVPI * 0.25f);
    return decodeEqualAreaOctahedral((texel + rand) / ENVIRONMENT_IMPORTANCE_SIZE);
}

#endif

#endif
