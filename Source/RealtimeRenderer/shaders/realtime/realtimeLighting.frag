#include "realtimeCommon.hlsl"
#include "realtimeLights.hlsl"
#include "realtime/shadowCommon.hlsl"
#include "sharedIncludes/depthConventions.h"
#include "sharedIncludes/cullingTypes.h"

//keep in sync with RealtimeLightingStage::PushConstants
struct LightingPushConstants
{
	uint lightCount;
	float ambient; //Realtime.Lighting.Ambient
	uint debugView; //Realtime.DebugView
	uint debugShadowLight; //_DEBUG.Shadows.Light, ~0u: the first visible shadow caster reaching the pixel
};
PUSH_CONSTANTS_DECLARE(LightingPushConstants, g_lighting);

Texture2D<uint4> g_visibility : register(t2, space0);
StructuredBuffer<RealtimeLightGPU> g_realtimeLights : register(t5, space0);
//CullingStage visible list: uint count, padding, light index per visible light
ByteAddressBuffer g_visibleLights : register(t27, space0);
//ShadowRequestStage tile requests, SHADOW_TILE_REQUEST_SIZE_IN_BYTES per tile
ByteAddressBuffer g_shadowTileRequests : register(t31, space0);

struct Input
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD0;
};

struct LitSurface
{
	float3 positionWS;
	float3 normalWS;
	float3 albedo;
	float metalness;
	float roughness;
	float occlusion;
	float3 emissive;
};

static const float3 SKY_TINT = float3(0.6f, 0.7f, 1.f);

//through the pixel center, from the camera
float3 viewRayDirection(float2 pixel)
{
	float2 ndc = platformUVToNdc(pixel * g_realtimeView.renderResolution.zw);
	float4 p = mul(g_realtimeView.clipToWorld, float4(ndc, DEPTH_NEAR, 1.f));
	return normalize(p.xyz / p.w - g_realtimeView.cameraPositionWS.xyz);
}

//ray against the triangle's plane: barycentrics of the hit, false if the ray runs (nearly) parallel to it
bool intersectTrianglePlane(float3 origin, float3 dir, float3 p0, float3 p1, float3 p2, out float t, out float3 barycentrics)
{
	float3 e1 = p1 - p0;
	float3 e2 = p2 - p0;
	float3 pv = cross(dir, e2);
	float det = dot(e1, pv);
	t = 0.f;
	barycentrics = float3(1.f, 0.f, 0.f) / 3.f;
	if (abs(det) < 1e-12f)
	{
		return false;
	}
	float invDet = 1.f / det;
	float3 tv = origin - p0;
	float u = dot(tv, pv) * invDet;
	float3 qv = cross(tv, e1);
	float v = dot(dir, qv) * invDet;
	t = dot(e2, qv) * invDet;
	barycentrics = float3(1.f - u - v, u, v);
	return true;
}

float4 sampleMaterialTexture(uint2 texIndexAndScale, float2 uv, float2 uvDx, float2 uvDy)
{
	float2 scale = unpackTextureTransformScale(texIndexAndScale.y);
	return g_textures2D[NonUniformResourceIndex(texIndexAndScale.x)].SampleGrad(g_colorSampler, uv * scale, uvDx * scale, uvDy * scale);
}

LitSurface fetchSurface(uint instanceIndex, uint primitiveIndex, float2 uv, float2 uvDx, float2 uvDy, float3 viewDir)
{
	uint2 matMeshIndices = getMaterialAndMeshIndicesForInstance(instanceIndex);
	MeshEntryGPU meshEntry = getMeshEntry(matMeshIndices.y);
	MaterialEntryGPU mat = getMaterialEntry(matMeshIndices.x);
	RenderObjectTransformDataGPU transform = getTransformDataForInstance(instanceIndex);
	float3x4 objToWorld = transform.getObjToWorld();

	uint3 indices = fetchIndices(meshEntry.indexBuffer, primitiveIndex);
	float3 p0;
	float3 p1;
	float3 p2;
	fetchMeshPositions(meshEntry.positionBuffer, indices, p0, p1, p2);
	p0 = mul(objToWorld, float4(p0, 1.f));
	p1 = mul(objToWorld, float4(p1, 1.f));
	p2 = mul(objToWorld, float4(p2, 1.f));

	LitSurface surface;
	float t;
	float3 barycentrics;
	float3 cameraPos = g_realtimeView.cameraPositionWS.xyz;
	//the rasterizer found the pixel center inside the triangle, a grazing ray falls back to its centroid
	surface.positionWS = intersectTrianglePlane(cameraPos, viewDir, p0, p1, p2, t, barycentrics) ? cameraPos + viewDir * t : (p0 + p1 + p2) / 3.f;

	float3 geometryNormal = normalize(cross(p1 - p0, p2 - p0));
	if (dot(geometryNormal, viewDir) > 0.f)
	{
		geometryNormal = -geometryNormal;
	}
	surface.normalWS = geometryNormal;
	if (isValidPackedBufferInfo(meshEntry.normalBuffer))
	{
		float3 normalOS = fetchMeshNormal(meshEntry.normalBuffer, indices, barycentrics);
		//normals transform with the inverse transpose
		float3 normalWS = normalize(mul(normalOS, (float3x3)transform.getWorldToObj()));
		surface.normalWS = dot(normalWS, geometryNormal) < 0.f ? -normalWS : normalWS;
	}

	surface.albedo = mat.albedoTransparency.rgb;
	surface.metalness = mat.specularMetalness.a;
	surface.roughness = mat.emissiveRoughness.a;
	surface.occlusion = 1.f;
	surface.emissive = mat.emissiveRoughness.rgb;
	if (mat.albedoTexIndexAndScale.x != TEX_UNBOUND_INDEX)
	{
		surface.albedo *= sampleMaterialTexture(mat.albedoTexIndexAndScale, uv, uvDx, uvDy).rgb;
	}
	if (mat.ormTexIndexAndScale.x != TEX_UNBOUND_INDEX)
	{
		float3 orm = sampleMaterialTexture(mat.ormTexIndexAndScale, uv, uvDx, uvDy).rgb;
		surface.occlusion = orm.x;
		surface.roughness *= orm.y;
		surface.metalness *= orm.z;
	}
	if (mat.emissiveTexIndexAndScale.x != TEX_UNBOUND_INDEX)
	{
		surface.emissive *= sampleMaterialTexture(mat.emissiveTexIndexAndScale, uv, uvDx, uvDy).rgb;
	}
	return surface;
}

float distributionGGX(float NdotH, float a2)
{
	float d = NdotH * NdotH * (a2 - 1.f) + 1.f;
	return a2 / max(PI * d * d, 1e-8f);
}

//height correlated Smith, includes the 1 / (4 NdotL NdotV) of the microfacet BRDF
float visibilitySmithGGX(float NdotV, float NdotL, float a2)
{
	float v = NdotL * sqrt(NdotV * NdotV * (1.f - a2) + a2);
	float l = NdotV * sqrt(NdotL * NdotL * (1.f - a2) + a2);
	return 0.5f / max(v + l, 1e-8f);
}

uint getVisibleLightCount()
{
	return min(g_visibleLights.Load(0), g_lighting.lightCount);
}

uint getVisibleLightIndex(uint i)
{
	return g_visibleLights.Load(CULL_LIST_HEADER_SIZE_IN_BYTES + i * 4);
}

RealtimeLightGPU getVisibleLight(uint i)
{
	return g_realtimeLights[getVisibleLightIndex(i)];
}

//the requested level of the tile a light's shadow uses here (blue, green, yellow, red for levels 0 to 3, magenta for a tile
//without a request), tile borders dark, page borders darker, shaded by the light's N.L
float3 shadowTilesDebugColor(LitSurface surface)
{
	static const float3 levelColors[SHADOW_MAX_TILE_LEVEL + 1] = { float3(0.2f, 0.35f, 1.f), float3(0.2f, 0.9f, 0.3f), float3(1.f, 0.9f, 0.2f), float3(1.f, 0.25f, 0.15f) };
	uint visibleCount = getVisibleLightCount();
	for (uint i = 0; i < visibleCount; ++i)
	{
		uint lightIndex = getVisibleLightIndex(i);
		if (g_lighting.debugShadowLight != ~0u && lightIndex != g_lighting.debugShadowLight)
		{
			continue;
		}
		RealtimeLightGPU light = g_realtimeLights[lightIndex];
		RealtimeLightIncidence incidence = evaluateRealtimeLight(light, surface.positionWS);
		ShadowTileLookup lookup;
		if (all(incidence.irradiance <= 0.f) || !findShadowTile(lightIndex, light, surface.positionWS, g_realtimeView.cameraPositionWS.xyz, lookup))
		{
			continue;
		}

		uint levelPlusOne = g_shadowTileRequests.Load(lookup.tileIndex * SHADOW_TILE_REQUEST_SIZE_IN_BYTES);
		float3 color = levelPlusOne == 0 ? float3(1.f, 0.f, 1.f) : levelColors[min(levelPlusOne - 1, SHADOW_MAX_TILE_LEVEL)];
		uint pagesPerSide = 1u << (max(levelPlusOne, 1u) - 1);
		float2 pageUV = frac(lookup.tileUV * pagesPerSide);
		float2 tileBorder = min(lookup.tileUV, 1.f - lookup.tileUV);
		float2 pageBorder = min(pageUV, 1.f - pageUV);
		if (any(tileBorder < 0.01f))
		{
			color *= 0.15f;
		}
		else if (any(pageBorder < 0.015f))
		{
			color *= 0.55f;
		}
		return color * (0.35f + 0.65f * saturate(dot(surface.normalWS, incidence.toLightWS)));
	}
	return float3(0.08f, 0.08f, 0.08f);
}

//black (none) through blue, green, yellow to red at 16 lights and above
float3 lightCountToHeat(uint count)
{
	if (count == 0)
	{
		return float3(0.f, 0.f, 0.f);
	}
	float t = saturate((count - 1) / 15.f);
	float3 heat = saturate(float3(t * 3.f - 1.5f, 1.5f - abs(t * 3.f - 1.5f), 1.f - t * 3.f));
	return max(heat, 0.1f);
}

//the lights whose range and cone reach the surface
uint countLightsReaching(float3 positionWS)
{
	uint count = 0;
	uint visibleCount = getVisibleLightCount();
	for (uint i = 0; i < visibleCount; ++i)
	{
		if (any(evaluateRealtimeLight(getVisibleLight(i), positionWS).irradiance > 0.f))
		{
			++count;
		}
	}
	return count;
}

float3 shade(LitSurface surface, float3 toViewWS)
{
	float3 diffuseColor = surface.albedo * (1.f - surface.metalness);
	float3 f0 = lerp(float3(0.04f, 0.04f, 0.04f), surface.albedo, surface.metalness);
	float alpha = max(surface.roughness * surface.roughness, 0.002f);
	float a2 = alpha * alpha;
	float3 n = surface.normalWS;
	float NdotV = max(dot(n, toViewWS), 1e-4f);

	float3 color = surface.emissive + (diffuseColor + f0) * g_lighting.ambient * surface.occlusion;
	uint visibleCount = getVisibleLightCount();
	for (uint i = 0; i < visibleCount; ++i)
	{
		RealtimeLightIncidence incidence = evaluateRealtimeLight(getVisibleLight(i), surface.positionWS);
		float NdotL = dot(n, incidence.toLightWS);
		if (NdotL <= 0.f || all(incidence.irradiance <= 0.f))
		{
			continue;
		}
		float3 h = normalize(toViewWS + incidence.toLightWS);
		float NdotH = saturate(dot(n, h));
		float3 specular = distributionGGX(NdotH, a2) * visibilitySmithGGX(NdotV, NdotL, a2) * fresnelSchlick(f0, saturate(dot(toViewWS, h)));
		color += (diffuseColor * INVPI + specular) * incidence.irradiance * NdotL;
	}
	return color;
}

float4 main(Input input) : SV_TARGET
{
	uint4 visibility = g_visibility.Load(int3(input.pos.xy, 0));
	float2 uv = asfloat(visibility.zw);
	//the visibility uv's screen derivatives pick the texture mips, taken before any divergence. Wrong at triangle edges
	float2 uvDx = ddx(uv);
	float2 uvDy = ddy(uv);

	bool lightCountView = g_lighting.debugView == REALTIME_DEBUG_VIEW_LIGHT_COUNT;
	bool shadowTilesView = g_lighting.debugView == REALTIME_DEBUG_VIEW_SHADOW_TILES;
	if (visibility.x == 0)
	{
		return float4(lightCountView || shadowTilesView ? float3(0.05f, 0.05f, 0.05f) : SKY_TINT * g_lighting.ambient, 1.f);
	}

	float3 viewDir = viewRayDirection(input.pos.xy);
	LitSurface surface = fetchSurface(visibility.x - 1, visibility.y, uv, uvDx, uvDy, viewDir);
	if (lightCountView)
	{
		return float4(lightCountToHeat(countLightsReaching(surface.positionWS)), 1.f);
	}
	if (shadowTilesView)
	{
		return float4(shadowTilesDebugColor(surface), 1.f);
	}
	return float4(shade(surface, -viewDir), 1.f);
}
