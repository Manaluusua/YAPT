#ifndef MATERIALS_COMMON_HLSL_INCL
#define MATERIALS_COMMON_HLSL_INCL

#include "materialsCommonResources.hlsl"
#include "common/bsdfSample.hlsl"

#define MaterialMask_TwoSided (1 << 0)
#define MaterialMask_Dispersion (1 << 1)
#define MaterialMask_AlphaBlend (1 << 2)
#define TEX_UNBOUND_INDEX (~0)

template<typename Color>
struct SurfaceDefinitionT
{
    float3 coatingLayerNormal;
    float specularAmount;
    float3 baseLayerNormal;
    float clearCoatAmount;
    float3 geometryNormal;
    float clearCoatIOR;
    float3 tangent;
    float clearCoatRoughness;

	Color specular;
	float metalness;
	Color albedo;
	float transparency;
	Color absorption;
	float dielectricIOR;
	Color emissive;
	float roughness;
	
    float2 cauchysCoeffs;
	float anisotropy;
	float anisotropyRotation;

	Color sheenColor;
	float sheenRoughness;
	
	Color subsurfaceRadius; //already scaled, world units
	float subsurfaceAmount;
	
    float thinFilmThicknessNM;
	float sheenAmount;
	float emissionFocus;
    uint occlusionSpecDiffPacked;
	uint flags;
};

typedef SurfaceDefinitionT<float3> SurfaceDefinitionRGB;

bool isSurfaceTwoSided(uint flags)
{
	return (flags & MaterialMask_TwoSided) != 0;
}

bool hasDispersion(uint flags)
{
	return (flags & MaterialMask_Dispersion) != 0;
}

bool isAlphaBlended(uint flags)
{
	return (flags & MaterialMask_AlphaBlend) != 0;
}


template<typename Surface>
bool isDeltaDistribution(in float2 a2, in Surface surface)
{
    float roughnessMin = 0.1;
    if (surface.metalness == 1.f || surface.transparency == 1.f)
    {
        bool coatingIsRough = (surface.clearCoatAmount > 0 && !isDeltaGGX(surface.clearCoatRoughness)) ||
								(surface.sheenAmount > 0 && !isDeltaSheen(surface.sheenRoughness));
        bool baseIsRough = !isDeltaGGX(a2);
		
        return !coatingIsRough && !baseIsRough;

    }
    return false;

}

float bbLoadFloat(in uint bufferIndex, in uint bufferOffset)
{
    return asfloat(g_buffersRaw[NonUniformResourceIndex(bufferIndex)].Load(bufferOffset << 2));
}

float2 bbLoadFloat2(in uint bufferIndex, in uint bufferOffset)
{
    return asfloat(g_buffersRaw[NonUniformResourceIndex(bufferIndex)].Load2(bufferOffset << 2));
}

float3 bbLoadFloat3(in uint bufferIndex, in uint bufferOffset)
{
    return asfloat(g_buffersRaw[NonUniformResourceIndex(bufferIndex)].Load3(bufferOffset << 2));
}

float4 bbLoadFloat4(in uint bufferIndex, in uint bufferOffset)
{
    return asfloat(g_buffersRaw[NonUniformResourceIndex(bufferIndex)].Load4(bufferOffset << 2));
}

//stride and offset are sizes in dwords (uint32/float32)
void unpackBufferInfo(in uint2 val, out uint bufferIndex, out uint bufferStride, out uint bufferOffset)
{
	bufferIndex = val.y & 0xFFFF;
	bufferStride = val.y >> 16;
	bufferOffset = val.x;
}

float2 unpackTextureTransformScale(uint scale)
{
	return float2(f16tof32(scale & 0xFFFF), f16tof32(scale >> 16));
}

bool isValidPackedBufferInfo(in uint2 val)
{
	return val.x != uint(-1) && val.y != uint(-1);
}

uint3 fetchIndices(uint2 indexBuffer, uint primIndex)
{

	uint indexBufferIndex;
	uint indexBufferStridePacked;
	uint indexBufferOffset;
	
	unpackBufferInfo(indexBuffer, indexBufferIndex, indexBufferStridePacked, indexBufferOffset);
	
	uint extraOffset = indexBufferStridePacked >> 8;
	uint indexBufferStride = indexBufferStridePacked & 0xFF;

	uint3 indices;

	if (indexBufferStride == 2) //stride of 2 means 16 bit indices
	{
		uint first = primIndex * 3 + (extraOffset >> 1);
		uint dword = indexBufferOffset + (first >> 1);
		uint val0 = g_buffersRaw[NonUniformResourceIndex(indexBufferIndex)].Load(dword << 2);
		uint val1 = g_buffersRaw[NonUniformResourceIndex(indexBufferIndex)].Load((dword + 1) << 2);
		indices = (first & 1) != 0 ? uint3(val0 >> 16, val1 & 0xFFFF, val1 >> 16) : uint3(val0 & 0xFFFF, val0 >> 16, val1 & 0xFFFF);
	}
	else
	{
        indices.x = g_buffersRaw[NonUniformResourceIndex(indexBufferIndex)].Load((primIndex * indexBufferStride + indexBufferOffset) << 2);
        indices.y = g_buffersRaw[NonUniformResourceIndex(indexBufferIndex)].Load((primIndex * indexBufferStride + indexBufferOffset + 1) << 2);
        indices.z = g_buffersRaw[NonUniformResourceIndex(indexBufferIndex)].Load((primIndex * indexBufferStride + indexBufferOffset + 2) << 2);
    }

	return indices;
}

void fetchMeshPositions(in uint2 posBuffer, in uint3 indices, out float3 p1, out float3 p2, out float3 p3)
{
	uint bufferIndex;
	uint bufferStride;
	uint bufferOffset;

	unpackBufferInfo(posBuffer, bufferIndex, bufferStride, bufferOffset);

	p1 = bbLoadFloat3(bufferIndex, bufferOffset + indices.x * bufferStride);
	p2 = bbLoadFloat3(bufferIndex, bufferOffset + indices.y * bufferStride);
	p3 = bbLoadFloat3(bufferIndex, bufferOffset + indices.z * bufferStride);
}

float3 fetchMeshVertexPosition(in uint2 posBuffer, in uint vertexIndex)
{
	uint bufferIndex;
	uint bufferStride;
	uint bufferOffset;

	unpackBufferInfo(posBuffer, bufferIndex, bufferStride, bufferOffset);
	return bbLoadFloat3(bufferIndex, bufferOffset + vertexIndex * bufferStride);
}

float3 fetchMeshPosition(in uint2 posBuffer, in uint3 indices, in float3 barycentrics)
{
	
	float3 p1;
	float3 p2;
	float3 p3;
	fetchMeshPositions(posBuffer, indices, p1, p2, p3);
	return barycentrics.x * p1 + barycentrics.y * p2 + barycentrics.z * p3;
}

void fetchMeshNormals(in uint2 normalBuffer, in uint3 indices, out float3 n1, out float3 n2, out float3 n3)
{
	uint bufferIndex;
	uint bufferStride;
	uint bufferOffset;

	unpackBufferInfo(normalBuffer, bufferIndex, bufferStride, bufferOffset);

	n1 = bbLoadFloat3(bufferIndex, bufferOffset + indices.x * bufferStride);
	n2 = bbLoadFloat3(bufferIndex, bufferOffset + indices.y * bufferStride);
	n3 = bbLoadFloat3(bufferIndex, bufferOffset + indices.z * bufferStride);

}

float3 fetchMeshNormal(in uint2 normalBuffer, in uint3 indices, in float3 barycentrics)
{
	float3 n1;
	float3 n2;
	float3 n3;

	fetchMeshNormals(normalBuffer, indices, n1, n2, n3);

	return normalize(barycentrics.x * n1 + barycentrics.y * n2 + barycentrics.z * n3);
}

float3 fetchMeshTriangleNormal(in uint2 posBuffer, in uint3 indices, in float3 barycentrics)
{
    float3 p1;
    float3 p2;
    float3 p3;
    fetchMeshPositions(posBuffer, indices, p1, p2, p3);

    return normalize(cross(p2 - p1, p3 - p1));
}

bool meshHasValidTangents(in uint2 tangentBuffer)
{
	return isValidPackedBufferInfo(tangentBuffer);
}

//for meshes without uvs. Not along an axis, since the normals of boxes are
static const float4 MISSING_TANGENT = float4(0.36f, 0.48f, 0.8f, 1.f);

void fetchMeshTangents(in uint2 tangentBuffer, in uint3 indices, out float4 t1, out float4 t2, out float4 t3)
{
	uint bufferIndex;
	uint bufferStride;
	uint bufferOffset;

	unpackBufferInfo(tangentBuffer, bufferIndex, bufferStride, bufferOffset);

	t1 = bbLoadFloat4(bufferIndex, bufferOffset + indices.x * bufferStride);
	t2 = bbLoadFloat4(bufferIndex, bufferOffset + indices.y * bufferStride);
	t3 = bbLoadFloat4(bufferIndex, bufferOffset + indices.z * bufferStride);
}

//w is the sign of the bitangent like in glTF: cross(normal, tangent.xyz) * tangent.w
float4 fetchMeshTangent(in uint2 tangentBuffer, in uint3 indices, in float3 barycentrics)
{
	if (!meshHasValidTangents(tangentBuffer))
	{
		return MISSING_TANGENT;
	}

	float4 t1;
	float4 t2;
	float4 t3;
	fetchMeshTangents(tangentBuffer, indices, t1, t2, t3);

	float4 tangent = barycentrics.x * t1 + barycentrics.y * t2 + barycentrics.z * t3;
	return float4(normalize(tangent.xyz), tangent.w < 0.f ? -1.f : 1.f);
}

bool meshHasValidUVs(in uint2 uvBuffer)
{
	return isValidPackedBufferInfo(uvBuffer);
}

void fetchMeshUVs(in uint2 uvBuffer, in uint3 indices, out float2 uv1, out float2 uv2, out float2 uv3)
{
	uint bufferIndex;
	uint bufferStride;
	uint bufferOffset;

	unpackBufferInfo(uvBuffer, bufferIndex, bufferStride, bufferOffset);

	uv1 = bbLoadFloat2(bufferIndex, bufferOffset + indices.x * bufferStride);
	uv2 = bbLoadFloat2(bufferIndex, bufferOffset + indices.y * bufferStride);
	uv3 = bbLoadFloat2(bufferIndex, bufferOffset + indices.z * bufferStride);
}

float2 fetchMeshVertexUV(in uint2 uvBuffer, in uint vertexIndex)
{
	uint bufferIndex;
	uint bufferStride;
	uint bufferOffset;

	unpackBufferInfo(uvBuffer, bufferIndex, bufferStride, bufferOffset);
	return bbLoadFloat2(bufferIndex, bufferOffset + vertexIndex * bufferStride);
}

float2 fetchMeshUV(in uint2 uvBuffer, in uint3 indices, in float3 barycentrics)
{

	float2 uv1;
	float2 uv2;
	float2 uv3;
	fetchMeshUVs(uvBuffer, indices, uv1, uv2, uv3);
	return barycentrics.x * uv1 + barycentrics.y * uv2 + barycentrics.z * uv3;
}

uint packOcclusion(float diffuseOcclusion, float specularOcclusion)
{
    return f32tof16(diffuseOcclusion) | f32tof16(specularOcclusion) << 16;
}

void unpackOcclusion(uint packedDiffSpecOcclusion, out float diffuseOcclusion, out float specOcclusion)
{
    diffuseOcclusion = f16tof32(packedDiffSpecOcclusion & 0xFFFF);
    specOcclusion = f16tof32(packedDiffSpecOcclusion >> 16);
}

void fetchSurfaceMaterialParameters(in MaterialEntryGPU matEntry, inout SurfaceDefinitionRGB surfaceDef, float3 geometryNormal, float3 normalBase, float3 normalCoating, float3 tangent)
{
	

	surfaceDef.albedo = matEntry.albedoTransparency.xyz;
	surfaceDef.transparency = matEntry.albedoTransparency.a;
	surfaceDef.specular = matEntry.specularMetalness.xyz;
	surfaceDef.metalness = matEntry.specularMetalness.a;
	surfaceDef.absorption = matEntry.absorptionDielectricIOR.xyz;
	surfaceDef.dielectricIOR = matEntry.absorptionDielectricIOR.a;
	surfaceDef.emissive = matEntry.emissiveRoughness.xyz;
	surfaceDef.emissionFocus = matEntry.emissionFocus;
	surfaceDef.roughness = matEntry.emissiveRoughness.a;
	surfaceDef.specularAmount = matEntry.specAmountClearCoatAmountIORRoughness.x;
	surfaceDef.clearCoatAmount = matEntry.specAmountClearCoatAmountIORRoughness.y;
	surfaceDef.clearCoatIOR = matEntry.specAmountClearCoatAmountIORRoughness.z;
	surfaceDef.clearCoatRoughness = matEntry.specAmountClearCoatAmountIORRoughness.w;
	surfaceDef.cauchysCoeffs = matEntry.cauchysCoefficients.xy;

	surfaceDef.anisotropy = matEntry.anisotropy;
	surfaceDef.anisotropyRotation = matEntry.anisotropyRotation;
    surfaceDef.thinFilmThicknessNM = matEntry.thinFilmThicknessNM;
	surfaceDef.flags = matEntry.materialMask;
	
	surfaceDef.sheenColor = matEntry.sheenColorRoughness.rgb;
	surfaceDef.sheenRoughness = matEntry.sheenColorRoughness.a;
	surfaceDef.sheenAmount = matEntry.sheenAmount;
	
	surfaceDef.subsurfaceRadius = matEntry.subsurfaceRadiusAmount.xyz;
	surfaceDef.subsurfaceAmount = matEntry.subsurfaceRadiusAmount.w;
	
	surfaceDef.sheenRoughness = max(surfaceDef.sheenRoughness, 0.07f); //minimum sheen roughness is 0.07
    surfaceDef.occlusionSpecDiffPacked = packOcclusion(1.0f, 1.0f);
	
    surfaceDef.coatingLayerNormal = normalCoating;
    surfaceDef.baseLayerNormal = normalBase;
    surfaceDef.geometryNormal = geometryNormal;
    surfaceDef.tangent = tangent;

}

#if MATERIAL_TEXTURE_GRADIENTS
//the uv's screen derivatives select the mips, and neighbouring pixels can use different materials
struct MaterialUV
{
	float2 uv;
	float2 uvDx;
	float2 uvDy;
};

float4 sampleMaterialTexture(in uint2 texIndexAndScale, in MaterialUV uv)
{
	float2 uvScale = unpackTextureTransformScale(texIndexAndScale.y);
	return g_textures2D[NonUniformResourceIndex(texIndexAndScale.x)].SampleGrad(g_colorSampler, uv.uv * uvScale, uv.uvDx * uvScale, uv.uvDy * uvScale);
}
#else
typedef float2 MaterialUV;

float4 sampleMaterialTexture(in uint2 texIndexAndScale, in MaterialUV uv)
{
	float2 uvScale = unpackTextureTransformScale(texIndexAndScale.y);
	return g_textures2D[NonUniformResourceIndex(texIndexAndScale.x)].SampleLevel(g_colorSampler, uv * uvScale, 0);
}
#endif

//normal and tangent are the ones of the mesh. When the surface's normal was turned to the back side, the mapped one is turned as well
void modifySurfaceMaterialParametersWithTextures(in MaterialEntryGPU matEntry, in MaterialUV uv, in float3 normal, in float4 tangent, inout SurfaceDefinitionRGB surfaceDef)
{

	if(matEntry.albedoTexIndexAndScale.x != TEX_UNBOUND_INDEX)
	{
		float4 atex = sampleMaterialTexture(matEntry.albedoTexIndexAndScale, uv);
		surfaceDef.albedo *= atex.rgb;
		if (isAlphaBlended(surfaceDef.flags))
		{
	
			surfaceDef.transparency = 1.f - atex.a * (1.f - surfaceDef.transparency);
		}
	}
	
	if(matEntry.normalTexIndexAndScale.x != TEX_UNBOUND_INDEX)
	{
		float3 n = sampleMaterialTexture(matEntry.normalTexIndexAndScale, uv).xyz; //TODO: pack normal to something better, octahedral?
        n = normalize(n * 2.f - 1.f);
        float3x3 tbase = constructBasisTransform(normal, tangent.xyz); //its last axis is cross(tangent, normal)
        float3 newNormal = mul(float3(n.x, n.z, -n.y * tangent.w), tbase);
        surfaceDef.baseLayerNormal = dot(surfaceDef.baseLayerNormal, normal) < 0.f ? -newNormal : newNormal;
    }
	
	if(matEntry.ormTexIndexAndScale.x != TEX_UNBOUND_INDEX)
	{
		float4 orm = sampleMaterialTexture(matEntry.ormTexIndexAndScale, uv);
        surfaceDef.occlusionSpecDiffPacked = packOcclusion(orm.x, orm.x); //for now assume both. accumulate instead of set?
		//texture scales the material values (glTF convention), e.g. roughness-only maps come with metalness 0 and a white metal channel
		surfaceDef.roughness *= orm.y;
		surfaceDef.metalness *= orm.z;
	}
	
	if(matEntry.emissiveTexIndexAndScale.x != TEX_UNBOUND_INDEX)
	{
		float4 emissive = sampleMaterialTexture(matEntry.emissiveTexIndexAndScale, uv);
		surfaceDef.emissive *= emissive.rgb;
	}
	
}

float regularize(float linearRoughness, bool squared)
{
    float r = squared ? linearRoughness * linearRoughness : linearRoughness;
	
    if (r < 0.3f)
    {
		r = clamp(r * 2.f, 0.1f, 0.3f);
        return squared ? sqrt(r) : r;
		//TODO: deal with anisotropy
    }
    return linearRoughness;

}

void regularizeMaterial(inout SurfaceDefinitionRGB surfaceDef)
{
    surfaceDef.roughness = regularize(surfaceDef.roughness, true);
    surfaceDef.sheenRoughness = regularize(surfaceDef.sheenRoughness, false);
    surfaceDef.clearCoatRoughness = regularize(surfaceDef.clearCoatRoughness, true);
}

void modifySurfaceEmissionWithTexture(in MaterialEntryGPU matEntry, in MaterialUV uv, inout SurfaceDefinitionRGB surfaceDef)
{
    if (matEntry.emissiveTexIndexAndScale.x != TEX_UNBOUND_INDEX)
    {
        float4 emissive = sampleMaterialTexture(matEntry.emissiveTexIndexAndScale, uv);
        surfaceDef.emissive *= emissive.rgb;
    }
}

float3 orientToSameSide(float3 wo, float3 n)
{
    if (dot(wo, n) < 0)
    {
        return -n;
    }
    return n;

}

void handleTwoSidedMaterialOrientation(inout SurfaceDefinitionRGB surfaceDef, float3 wo)
{
    if (surfaceDef.transparency == 0 && isSurfaceTwoSided(surfaceDef.flags))
    {
        surfaceDef.baseLayerNormal = orientToSameSide(wo, surfaceDef.baseLayerNormal);
        surfaceDef.coatingLayerNormal = orientToSameSide(wo, surfaceDef.coatingLayerNormal);
        surfaceDef.geometryNormal = orientToSameSide(wo, surfaceDef.geometryNormal);
    }
}

float3 nudgeNormal(float3 rayDir, float3 normal, float roughness, float transparency, bool twoSided)
{
	//if two sided, flip normal if view ray hitting from backside
	//when ray too orthogonal to a normal, nudge the normal (if transparent, nudge a bit more since (rough) transparency can generate very high peaks of energy from these cases) 
	{
        float rayDotN = dot(rayDir, normal);

        if (twoSided)
        {
            if (rayDotN > 0)
            {
                normal = -normal;
            }
        }

        float rayOrthogonalThreshold = 0.05f;
        float rayOrthogonalNudgeFactor = 0.05f;

        if (transparency != 0.f)
        {
            float RAY_ORTHOGONAL_THRESHOLD_MAX_ROUGHNESS = 0.2f;
            float RAY_ORTHOGONAL_NUDGE_FACTOR_MAX_ROUGHNESS = 0.2f;

            rayOrthogonalThreshold = lerp(rayOrthogonalThreshold, RAY_ORTHOGONAL_THRESHOLD_MAX_ROUGHNESS, roughness);
            rayOrthogonalNudgeFactor = lerp(rayOrthogonalNudgeFactor, RAY_ORTHOGONAL_NUDGE_FACTOR_MAX_ROUGHNESS, roughness);
        }

        if (abs(rayDotN) < rayOrthogonalThreshold)
        {
            normal = normalize(normal - rayDir * rayOrthogonalNudgeFactor);
        }


    }
    return normal;
}

void setupSurfaceOrientation(inout SurfaceDefinitionRGB surfaceDef)
{
	//add tangent space rotation (could later on optimize out the sin & cos by providing these precalculated on cpu)
    if (MATERIAL_FEATURE_ANISOTROPY && surfaceDef.anisotropyRotation > 0)
    {
        float rotAngle = surfaceDef.anisotropyRotation * 2 * PI;
        float cosA = cos(rotAngle);
        float sinA = sin(rotAngle);
        float3x3 rot = float3x3(cosA, 0, sinA,
								0, 1, 0,
								-sinA, 0, cosA);
        surfaceDef.tangent = mul(rot, surfaceDef.tangent);
		
    }
}

float getRefractiveIndexForWavelength(float2 cauchysCoeffs, float waveLengthNM)
{
#ifdef DISABLE_SPECTRAL_SAMPLES
    float waveLengthum = 589.f * 0.001f;
#else
    float waveLengthum = waveLengthNM * 0.001f;
#endif
    return cauchysCoeffs.x + (cauchysCoeffs.y / (waveLengthum * waveLengthum)); //assume cauchys coeffs are in micrometers
}

//assume that the incident surface is aligned with the surface beneath the film
//etaR = nFilm / nIncident
float calculateOpticalPathDifference(float etaR, float cosIncident, float nFilm, float filmThickness)
{
    float cosRefractedSqr = 1.f - (1.f - cosIncident * cosIncident) / (etaR * etaR);
    if (cosRefractedSqr < 0)
    {
        return 0;
    }

    return 2 * nFilm * filmThickness * sqrt(cosRefractedSqr);
}
//-1 fully destructive, 1 fully constructive. phaseShift is in wavelengths
float calculateThinFilmInferenceWithOPD(float waveLambda, float opd, float phaseShift)
{
    float m = opd / waveLambda + phaseShift;
    return cos(2 * m * PI);
	
	//faster (incorrect) inference approx
    //float fraction = m - floor(m);
    //return lerp(-1.f, 1.f, 2.f * abs(fraction - 0.5f)); //constructive if m is integer multiple, destructive if frac(m) == 0.5f
}

float4 calculateThinFilmInference(float4 waveLength, float nFilm, float etaRTop, float phaseShift, float cosIncident, float filmThickness)
{
    const float INCOHERENCE_THRESHOLD = 1200;
    const float INCOHERENCE_FADE = 200;
    const float INCOHERENCE_FADE_INV = 1.f / 200;
    if (filmThickness > INCOHERENCE_THRESHOLD)
        return 0.f;
	
    float opd = calculateOpticalPathDifference(etaRTop, cosIncident, nFilm, filmThickness);
    float4 v = float4(calculateThinFilmInferenceWithOPD(waveLength.x, opd, phaseShift),
						calculateThinFilmInferenceWithOPD(waveLength.y, opd, phaseShift),
						calculateThinFilmInferenceWithOPD(waveLength.z, opd, phaseShift),
						calculateThinFilmInferenceWithOPD(waveLength.w, opd, phaseShift));
	
    return lerp(v, 0.f, max(0, filmThickness - INCOHERENCE_THRESHOLD + INCOHERENCE_FADE) * INCOHERENCE_FADE_INV);

}

//A1 and A2 are the reflected intensities of the top and bottom of the film, combined as two coherent beams
float4 applyThinFilmInference(float4 waveLength, float4 A1, float4 A2, float nFilm, float etaRTop, float phaseShift, float cosIncident, float filmThickness)
{
    if (!any(A1))
    {
        return A2;
    }
    if (!any(A2))
    {
        return A1;
    }
	
    float4 m = calculateThinFilmInference(waveLength, nFilm, etaRTop, phaseShift, cosIncident, filmThickness);
    return max(float4(0, 0, 0, 0), A1 + A2 + 2 * sqrt(max(0, A1 * A2)) * m);
}


#endif