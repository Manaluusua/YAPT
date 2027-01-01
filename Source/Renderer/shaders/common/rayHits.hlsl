#ifndef RAY_HITS_HLSL_INCL
#define RAY_HITS_HLSL_INCL

#include "materials/materialsCommon.hlsl"
#include "common/miscBrdf.hlsl"
#include "common/sceneInstanceData.hlsl"

// "A Fast and Robust Method for Avoiding Self-Intersection", Ray Tracing Gems, chapter 6.
float3 spawnRayOrigin(float3 position, float3 geometryNormal, float3 rayDir)
{
    const float originThreshold = 1.0f / 32.0f;
    const float floatScale = 1.0f / 65536.0f;
    const float intScale = 256.0f;

    float3 n = dot(rayDir, geometryNormal) < 0.f ? -geometryNormal : geometryNormal;
    int3 offsetInt = int3(intScale * n);
    int3 signedOffset = int3(position.x < 0 ? -offsetInt.x : offsetInt.x, position.y < 0 ? -offsetInt.y : offsetInt.y, position.z < 0 ? -offsetInt.z : offsetInt.z);
    float3 offsetPosition = asfloat(asint(position) + signedOffset);
    return float3(abs(position.x) < originThreshold ? position.x + floatScale * n.x : offsetPosition.x,
                  abs(position.y) < originThreshold ? position.y + floatScale * n.y : offsetPosition.y,
                  abs(position.z) < originThreshold ? position.z + floatScale * n.z : offsetPosition.z);
}

//spawnRayOrigin assumes this precision, origin + dir * t loses too much on long rays
float3 calculateHitPositionWS(uint instanceIndex, uint primitiveIndex, float2 barycentrics)
{
    uint2 matMeshIndices = getMaterialAndMeshIndicesForInstance(instanceIndex);
    MeshEntryGPU meshEntry = getMeshEntry(matMeshIndices.y);
    uint3 indices = fetchIndices(meshEntry.indexBuffer, primitiveIndex);
    float3 posOS = fetchMeshPosition(meshEntry.positionBuffer, indices, float3(1.f - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y));
    return mul(getTransformDataForInstance(instanceIndex).getObjToWorld(), float4(posOS, 1.f));
}

bool alphaTestPasses(uint instanceIndex, uint primitiveIndex, float2 barycentrics2)
{
    uint2 matMeshIndices = getMaterialAndMeshIndicesForInstance(instanceIndex);
    MaterialEntryGPU matEntry = getMaterialEntry(matMeshIndices.x);
    if (matEntry.alphaCutoff <= 0.f || matEntry.albedoTexIndexAndScale.x == TEX_UNBOUND_INDEX)
    {
        return true;
    }

    MeshEntryGPU meshEntry = getMeshEntry(matMeshIndices.y);
    if (!meshHasValidUVs(meshEntry.uvBuffer))
    {
        return true;
    }

    float3 barycentrics = float3(1 - barycentrics2.x - barycentrics2.y, barycentrics2.x, barycentrics2.y);
    uint3 indices = fetchIndices(meshEntry.indexBuffer, primitiveIndex);
    float2 uv = fetchMeshUV(meshEntry.uvBuffer, indices, barycentrics);
    float2 uvScale = unpackTextureTransformScale(matEntry.albedoTexIndexAndScale.y);
    float alpha = g_textures2D[NonUniformResourceIndex(matEntry.albedoTexIndexAndScale.x)].SampleLevel(g_colorSampler, uv * uvScale, 0).a;
    return alpha >= matEntry.alphaCutoff;
}

//runs a RayQuery to its end
#define PROCEED_ALPHA_TESTED(q) \
    while (q.Proceed()) \
    { \
        if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && alphaTestPasses(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics())) \
        { \
            q.CommitNonOpaqueTriangleHit(); \
        } \
    }

//in world space. The normals of two-sided surfaces are turned to the side that the ray hit
struct RayHit
{
	float3 positionWS;
	float3 triangleNormalWS;
	float3 normalWS; //interpolated
	float3 albedo;
	float3 emission; //towards the origin of the ray
	bool backSide; //of a one-sided surface, which is black there
};

//uvWidth: size of the footprint in uv space, 0 reads mip 0
float3 sampleRayHitTexture(uint2 texIndexAndScale, float2 uv, float uvWidth)
{
	float2 uvScale = unpackTextureTransformScale(texIndexAndScale.y);
	return g_textures2D[NonUniformResourceIndex(texIndexAndScale.x)].SampleGrad(g_colorSampler, uv * uvScale, float2(uvWidth * uvScale.x, 0.f), float2(0.f, uvWidth * uvScale.y)).rgb;
}

//rayDirWS: normalized. rayWidth: at the hit, in world units. The length of the ray times the square root of the solid angle it stands for
RayHit fetchRayHit(uint instanceIndex, uint primitiveIndex, float2 barycentrics2, float3 rayDirWS, float rayWidth)
{
	uint2 matMeshIndices = getMaterialAndMeshIndicesForInstance(instanceIndex);
	MaterialEntryGPU matEntry = getMaterialEntry(matMeshIndices.x);
	MeshEntryGPU meshEntry = getMeshEntry(matMeshIndices.y);
	RenderObjectTransformDataGPU transform = getTransformDataForInstance(instanceIndex);
	float3x3 worldToObj = (float3x3)transform.getWorldToObj();

	float3 barycentrics = float3(1.f - barycentrics2.x - barycentrics2.y, barycentrics2.x, barycentrics2.y);
	uint3 indices = fetchIndices(meshEntry.indexBuffer, primitiveIndex);
	float3 p0;
	float3 p1;
	float3 p2;
	fetchMeshPositions(meshEntry.positionBuffer, indices, p0, p1, p2);

	RayHit hit;
	hit.positionWS = mul(transform.getObjToWorld(), float4(barycentrics.x * p0 + barycentrics.y * p1 + barycentrics.z * p2, 1.f));
	hit.triangleNormalWS = normalize(mul(cross(p1 - p0, p2 - p0), worldToObj));
	hit.normalWS = normalize(mul(fetchMeshNormal(meshEntry.normalBuffer, indices, barycentrics), worldToObj));
	hit.albedo = 0.f;
	hit.emission = 0.f;

	bool fromBehind = dot(hit.triangleNormalWS, rayDirWS) > 0.f;
	hit.backSide = fromBehind && !isSurfaceTwoSided(matEntry.materialMask);
	if (hit.backSide)
	{
		return hit;
	}
	if (fromBehind)
	{
		hit.triangleNormalWS = -hit.triangleNormalWS;
		hit.normalWS = -hit.normalWS;
	}
	hit.albedo = matEntry.albedoTransparency.rgb;
	hit.emission = matEntry.emissiveRoughness.rgb * evaluateEmissionProfile(dot(hit.triangleNormalWS, -rayDirWS), matEntry.emissionFocus);

	bool hasAlbedoTexture = matEntry.albedoTexIndexAndScale.x != TEX_UNBOUND_INDEX;
	bool hasEmissiveTexture = matEntry.emissiveTexIndexAndScale.x != TEX_UNBOUND_INDEX;
	if (hasAlbedoTexture || hasEmissiveTexture)
	{
		float2 uv = 0.5f;
		float uvWidth = 0.f;
		if (meshHasValidUVs(meshEntry.uvBuffer))
		{
			float2 uv0;
			float2 uv1;
			float2 uv2;
			fetchMeshUVs(meshEntry.uvBuffer, indices, uv0, uv1, uv2);
			uv = barycentrics.x * uv0 + barycentrics.y * uv1 + barycentrics.z * uv2;

			float3x3 objToWorld = (float3x3)transform.getObjToWorld();
			float2 uvEdge1 = uv1 - uv0;
			float2 uvEdge2 = uv2 - uv0;
			float uvArea = abs(uvEdge1.x * uvEdge2.y - uvEdge1.y * uvEdge2.x);
			float worldArea = length(cross(mul(objToWorld, p1 - p0), mul(objToWorld, p2 - p0)));
			uvWidth = rayWidth * sqrt(uvArea / max(worldArea, 1e-20f));
		}
		if (hasAlbedoTexture)
		{
			hit.albedo *= sampleRayHitTexture(matEntry.albedoTexIndexAndScale, uv, uvWidth);
		}
		if (hasEmissiveTexture)
		{
			hit.emission *= sampleRayHitTexture(matEntry.emissiveTexIndexAndScale, uv, uvWidth);
		}
	}
	return hit;
}

#endif
