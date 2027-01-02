#define MATERIAL_TEXTURE_GRADIENTS 1
#include "realtimeCommon.hlsl"
#include "materials/materialColorRGB.hlsl"
#include "materials/materialEvaluation.hlsl"
#include "realtimeLights.hlsl"
#include "realtime/lightGrid.hlsl"
#include "realtime/visibilitySurface.hlsl"
#include "shadingTargets.hlsl"
#include "realtime/shadowCommon.hlsl"
#include "realtime/gi/giPixelLight.hlsl"
#include "realtime/reflections/reflectionCommon.hlsl"
#include "sharedIncludes/depthConventions.h"

//keep in sync with RealtimeLightingStage::PushConstants
struct LightingPushConstants
{
	uint lightCount;
	float ambient; //Realtime.Lighting.Ambient
	uint debugView; //Realtime.DebugView
	uint debugShadowLight; //_DEBUG.Shadows.Light, ~0u: the first visible shadow caster reaching the pixel
	uint poolPageCount; //ShadowAtlas view: pages of the pool's slices
	float normalBias; //Realtime.Shadows.NormalBias
	uint reflectionsEnabled; //Realtime.Reflections
	float reflectionMaxRoughness; //Realtime.Reflections.MaxRoughness
};
PUSH_CONSTANTS_DECLARE(LightingPushConstants, g_lighting);

Texture2D<uint4> g_visibility : register(t2, space0);
StructuredBuffer<RealtimeLightGPU> g_realtimeLights : register(t5, space0);
//ShadowRequestStage tile requests, SHADOW_TILE_REQUEST_SIZE_IN_BYTES per tile
ByteAddressBuffer g_shadowTileRequests : register(t31, space0);
//ShadowAtlasStage state after this frame's allocation
ByteAddressBuffer g_shadowTileHeaders : register(t32, space0);
ByteAddressBuffer g_shadowPageTables : register(t33, space0);
ByteAddressBuffer g_shadowPageMeta : register(t34, space0);
//the pool slices (ShadowRasterStage), the ones past the pool's are bound to the first one. Takes registers t50 to t57 in DX12
Texture2D<float> g_shadowSlices[SHADOW_MAX_POOL_SLICES] : register(t50, space0);

//neighbouring pixels can read different slices
float loadShadowSlice(uint slice, uint2 texel)
{
	return g_shadowSlices[NonUniformResourceIndex(slice)].Load(int3(texel, 0));
}

//the depth stored for a position inside a physical page, pageUV in [0, 1)
float loadShadowPageDepth(uint physicalPage, float2 pageUV)
{
	uint2 texel = shadowPhysicalPageTexel(physicalPage) + min((uint2)(pageUV * SHADOW_PAGE_SIZE), SHADOW_PAGE_SIZE - 1);
	return loadShadowSlice(shadowPhysicalPageSlice(physicalPage), texel);
}

struct Input
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD0;
};

struct LitSurface
{
	float3 positionWS;
	float3 normalWS; //interpolated, on the camera's side of the triangle
	float ambientOcclusion;
	SurfaceDefinition material; //world space
};

//evaluateSurface needs wo above the shading normals
float3 bendTowardsView(float3 normal, float3 toViewWS)
{
	const float MIN_COS_THETA = 1e-3f;
	float cosTheta = dot(normal, toViewWS);
	return cosTheta < MIN_COS_THETA ? normalize(normal + toViewWS * (MIN_COS_THETA - cosTheta)) : normal;
}

LitSurface fetchSurface(uint4 visibility, MaterialUV uv, float3 viewDir)
{
	uint instanceIndex = getVisibilityInstanceIndex(visibility);
	uint2 matMeshIndices = getMaterialAndMeshIndicesForInstance(instanceIndex);
	MeshEntryGPU meshEntry = getMeshEntry(matMeshIndices.y);
	MaterialEntryGPU matEntry = getMaterialEntry(matMeshIndices.x);
	RenderObjectTransformDataGPU transform = getTransformDataForInstance(instanceIndex);
	float3x4 objToWorld = transform.getObjToWorld();
	float3x3 worldToObj = (float3x3)transform.getWorldToObj();

	VisibilitySurface visible = fetchVisibilitySurface(visibility, meshEntry, transform, viewDir);
	LitSurface surface;
	surface.positionWS = visible.positionWS;

	float3 normalOS = visible.normalOS;
	if (isValidPackedBufferInfo(meshEntry.normalBuffer))
	{
		normalOS = fetchMeshNormal(meshEntry.normalBuffer, visible.indices, visible.barycentrics);
	}
	float3 meshNormalOS = normalOS;
	//normals transform with the inverse transpose
	if (dot(mul(normalOS, worldToObj), visible.normalWS) < 0.f)
	{
		normalOS = -normalOS;
	}
	surface.normalWS = normalize(mul(normalOS, worldToObj));
	float4 tangentOS = fetchMeshTangent(meshEntry.tangentBuffer, visible.indices, visible.barycentrics);

	//the normal map is applied in object space like in the path tracer
	SurfaceDefinition material;
	fetchSurfaceMaterialParameters(matEntry, material, normalOS, normalOS, normalOS, tangentOS.xyz);
	setupSurfaceOrientation(material);
	modifySurfaceMaterialParametersWithTextures(matEntry, uv, meshNormalOS, tangentOS, material);

	material.baseLayerNormal = bendTowardsView(normalize(mul(material.baseLayerNormal, worldToObj)), -viewDir);
	material.coatingLayerNormal = bendTowardsView(surface.normalWS, -viewDir);
	material.geometryNormal = material.coatingLayerNormal; //the triangle's own would show as facets where the light turns away
	material.tangent = normalize(mul((float3x3)objToWorld, material.tangent));
	material.roughness = max(material.roughness, 0.0448f); //MATERIAL_FEATURE_DELTA_LOBES is off, keeps roughness^2 above the isDeltaGGX limit

	//occlusion only affects the ambient light
	float specularOcclusion;
	unpackOcclusion(material.occlusionSpecDiffPacked, surface.ambientOcclusion, specularOcclusion);
	material.occlusionSpecDiffPacked = packOcclusion(1.f, 1.f);
	surface.material = material;
	return surface;
}

static const float3 SHADOW_LEVEL_COLORS[SHADOW_MAX_TILE_LEVEL + 1] = { float3(0.2f, 0.35f, 1.f), float3(0.2f, 0.9f, 0.3f), float3(1.f, 0.9f, 0.2f), float3(1.f, 0.25f, 0.15f) };

float3 hashToColor(uint h)
{
	h = hash(h + 1);
	return float3(h & 0xFF, (h >> 8) & 0xFF, (h >> 16) & 0xFF) / 255.f * 0.7f + 0.3f;
}

bool loadShadowDepthInTable(uint tileIndex, uint table, uint levelPlusOne, float2 tileUV, out float depth)
{
	depth = DEPTH_FAR;
	if (levelPlusOne == 0)
	{
		return false;
	}
	uint pagesPerSide = 1u << (levelPlusOne - 1);
	float2 inTile = tileUV * pagesPerSide;
	uint2 page = min((uint2)inTile, pagesPerSide - 1);
	uint entry = g_shadowPageTables.Load(shadowPageTableAddress(tileIndex, table, page.y * pagesPerSide + page.x));
	if ((entry & SHADOW_PAGE_ENTRY_RENDERED) == 0)
	{
		return false;
	}
	depth = loadShadowPageDepth(entry & SHADOW_PAGE_ENTRY_PHYSICAL_MASK, inTile - page);
	return true;
}

//the depth stored at a position on the view's grid (in tiles), false where its tile has no rendered page there. While a tile
//builds a finer level, receivers that came into view since only have a page there
bool loadShadowDepthAtGrid(ShadowViewGPU view, float2 grid, out float depth)
{
	depth = DEPTH_FAR;
	int2 gridTile = (int2)floor(grid);
	ShadowTileLookup tile = shadowGridTileLookup(view, gridTile);
	if (!tile.valid)
	{
		return false;
	}
	ShadowTileHeader header = loadShadowTileHeader(g_shadowTileHeaders, tile.tileIndex);
	uint activeLevelPlusOne = validActiveLevelPlusOne(header, tile);
	if (activeLevelPlusOne == 0)
	{
		return false;
	}
	float2 tileUV = grid - gridTile;
	if (loadShadowDepthInTable(tile.tileIndex, SHADOW_PAGE_TABLE_ACTIVE, activeLevelPlusOne, tileUV, depth))
	{
		return true;
	}
	return loadShadowDepthInTable(tile.tileIndex, SHADOW_PAGE_TABLE_PENDING, header.pendingLevelPlusOne, tileUV, depth);
}

//the fraction of a shadow casting light reaching the surface with the light in one of its poses, false without a rendered page there. The position is pushed along the normal by Realtime.Shadows.NormalBias
//texels of its tile's level, then filtered with 2x2 PCF in those texels: every tap is looked up through its own tile and page, as a
//neighbouring tile can be at another level. Taps without a rendered page are left out
bool samplePoseShadow(uint2 poseViews, RealtimeLightGPU light, LitSurface surface, out float visibility)
{
	visibility = 1.f;
	float3 cameraPositionWS = g_realtimeView.cameraPositionWS.xyz;
	ShadowTileLookup lookup;
	if (!findShadowTile(poseViews, light, surface.positionWS, cameraPositionWS, lookup))
	{
		return false;
	}
	uint levelPlusOne = validActiveLevelPlusOne(loadShadowTileHeader(g_shadowTileHeaders, lookup.tileIndex), lookup);
	if (levelPlusOne == 0)
	{
		return false;
	}
	float texelsPerTile = float(SHADOW_PAGE_SIZE << (levelPlusOne - 1));
	float3 positionWS = surface.positionWS + surface.normalWS * (g_lighting.normalBias * lookup.tileExtentWS / texelsPerTile);

	uint viewIndex;
	if (!selectShadowView(poseViews, light.type == LIGHT_TYPE_DIRECTIONAL, positionWS, cameraPositionWS, viewIndex))
	{
		return false;
	}
	ShadowViewGPU view = g_shadowViews[viewIndex];
	float3 positionLS = mul(view.worldToLight, float4(positionWS, 1.f)).xyz;
	if (view.type != SHADOW_VIEW_TYPE_DIRECTIONAL && positionLS.z <= view.params.y)
	{
		return false;
	}
	float receiverDepth = shadowViewDepth(view, positionLS);
	float4 gridClip = shadowViewGridClip(view, positionLS);
	float2 texel = gridClip.xy / gridClip.w * texelsPerTile - 0.5f;
	float2 base = floor(texel);
	float2 f = texel - base;
	float weights[4] = { (1.f - f.x) * (1.f - f.y), f.x * (1.f - f.y), (1.f - f.x) * f.y, f.x * f.y };

	float lit = 0.f;
	float total = 0.f;
	[unroll]
	for (uint tap = 0; tap < 4; ++tap)
	{
		float depth;
		if (loadShadowDepthAtGrid(view, (base + float2(tap & 1, tap >> 1) + 0.5f) / texelsPerTile, depth))
		{
			total += weights[tap];
			lit += depthIsFarther(receiverDepth, depth) ? 0.f : weights[tap];
		}
	}
	if (total <= 0.f)
	{
		return false;
	}
	visibility = lit / total;
	return true;
}

//While the light's new pose is still being rendered the previous one counts, the new one only where that has no page (the
//receiver came into view since). Without any page the surface is unshadowed
float shadowVisibility(uint lightIndex, RealtimeLightGPU light, LitSurface surface)
{
	float visibility;
	if (!samplePoseShadow(sampledShadowViews(lightIndex), light, surface, visibility) && loadShadowPoseState(g_lightShadowViews[lightIndex]).z != 0)
	{
		samplePoseShadow(requestedShadowViews(lightIndex), light, surface, visibility);
	}
	return visibility;
}

//the pool in the bottom right corner, a cell per page: free pages dark, the others colored by their tile (pages of a pending level
//paler) and shaded by the depths they hold, banded so the casters' shapes show. False outside it
bool shadowPoolInset(float2 pixel, out float3 color)
{
	color = float3(0.f, 0.f, 0.f);
	uint slices = max(g_lighting.poolPageCount / SHADOW_POOL_SLICE_PAGES, 1u);
	float2 resolution = g_realtimeView.renderResolution.xy;
	float cell = max(floor(min(resolution.y * 0.4f, resolution.x * 0.6f / slices) / SHADOW_POOL_SLICE_PAGES_PER_AXIS), 1.f);
	float sliceSize = cell * SHADOW_POOL_SLICE_PAGES_PER_AXIS;
	float gap = 4.f;
	float2 local = pixel - (resolution - float2(slices * (sliceSize + gap), sliceSize + gap));
	if (any(local < 0.f))
	{
		return false;
	}
	uint slice = (uint)(local.x / (sliceSize + gap));
	float2 inSlice = float2(local.x - slice * (sliceSize + gap), local.y);
	if (slice >= slices || any(inSlice >= sliceSize))
	{
		return true;
	}
	uint2 cellCoordinate = (uint2)(inSlice / cell);
	uint page = slice * SHADOW_POOL_SLICE_PAGES + cellCoordinate.y * SHADOW_POOL_SLICE_PAGES_PER_AXIS + cellCoordinate.x;
	uint owner = g_shadowPageMeta.Load(page * SHADOW_PAGE_META_SIZE_IN_BYTES);
	color = float3(0.06f, 0.06f, 0.07f);
	if (owner != SHADOW_PAGE_OWNER_FREE)
	{
		color = hashToColor(owner & SHADOW_PAGE_OWNER_TILE_MASK);
		if (((owner >> SHADOW_PAGE_OWNER_TABLE_SHIFT) & 1u) == SHADOW_PAGE_TABLE_PENDING)
		{
			color = lerp(color, float3(1.f, 1.f, 1.f), 0.5f);
		}
		float depth = loadShadowPageDepth(page, frac(inSlice / cell));
		float band = frac(log2(max(depth, 1e-6f)) * 8.f);
		color = depth <= DEPTH_FAR ? color * 0.3f : color * (0.35f + 0.65f * band);
	}
	float2 inCell = inSlice - cellCoordinate * cell;
	if (cell >= 4.f && any(inCell < 1.f))
	{
		color *= 0.5f;
	}
	return true;
}

//ShadowTiles: the requested level of the tile a light's shadow uses here (blue, green, yellow, red for levels 0 to 3, magenta
//for a tile without a request). ShadowAtlas: the tile's active level, every page tinted by its physical page, dark red where the
//page is not rendered, magenta without any backing, a yellow tile border while a finer level is pending.
//Tile borders dark, page borders darker, shaded by the light's N.L
float3 shadowDebugColor(LitSurface surface, uint2 pixel, bool atlasView)
{
	FroxelLights lights = beginFroxelLights(pixel, getViewDistance(surface.positionWS), g_lighting.lightCount);
	uint slot;
	while (nextFroxelLight(lights, slot))
	{
		uint lightIndex = getVisibleLightIndex(slot);
		if (g_lighting.debugShadowLight != ~0u && lightIndex != g_lighting.debugShadowLight)
		{
			continue;
		}
		RealtimeLightGPU light = g_realtimeLights[lightIndex];
		RealtimeLightIncidence incidence = evaluateRealtimeLight(light, surface.positionWS);
		uint2 poseViews = atlasView ? sampledShadowViews(lightIndex) : requestedShadowViews(lightIndex);
		ShadowTileLookup lookup;
		if (all(incidence.irradiance <= 0.f) || !findShadowTile(poseViews, light, surface.positionWS, g_realtimeView.cameraPositionWS.xyz, lookup))
		{
			continue;
		}

		uint levelPlusOne;
		bool pending = false;
		bool missing = false;
		bool shadowed = false;
		uint physicalPage = 0;
		if (atlasView)
		{
			ShadowTileHeader header = loadShadowTileHeader(g_shadowTileHeaders, lookup.tileIndex);
			levelPlusOne = validActiveLevelPlusOne(header, lookup);
			pending = levelPlusOne != 0 && header.pendingLevelPlusOne != 0;
			uint entry = g_shadowPageTables.Load(shadowPageTableAddress(lookup.tileIndex, SHADOW_PAGE_TABLE_ACTIVE, shadowPageInTile(lookup.tileUV, levelPlusOne)));
			missing = (entry & SHADOW_PAGE_ENTRY_RENDERED) == 0;
			physicalPage = entry & SHADOW_PAGE_ENTRY_PHYSICAL_MASK;
			if (levelPlusOne != 0 && !missing)
			{
				//one tap, no filtering or receiver bias: the caster depths are pushed away by the rendering's biases
				uint viewIndex;
				selectShadowView(poseViews, light.type == LIGHT_TYPE_DIRECTIONAL, surface.positionWS, g_realtimeView.cameraPositionWS.xyz, viewIndex);
				ShadowViewGPU view = g_shadowViews[viewIndex];
				float receiverDepth = shadowViewDepth(view, mul(view.worldToLight, float4(surface.positionWS, 1.f)).xyz);
				float pagesPerSide = float(1u << (levelPlusOne - 1));
				shadowed = loadShadowPageDepth(physicalPage, frac(lookup.tileUV * pagesPerSide)) > receiverDepth;
			}
		}
		else
		{
			levelPlusOne = g_shadowTileRequests.Load(lookup.tileIndex * SHADOW_TILE_REQUEST_SIZE_IN_BYTES + SHADOW_TILE_REQUEST_LEVEL_OFFSET);
		}
		float3 color = levelPlusOne == 0 ? float3(1.f, 0.f, 1.f) : SHADOW_LEVEL_COLORS[min(levelPlusOne - 1, SHADOW_MAX_TILE_LEVEL)];
		if (atlasView && levelPlusOne != 0)
		{
			color = missing ? float3(0.45f, 0.f, 0.f) : lerp(color, hashToColor(physicalPage), 0.35f);
			if (shadowed)
			{
				color *= 0.25f;
			}
		}
		uint pagesPerSide = 1u << (max(levelPlusOne, 1u) - 1);
		float2 pageUV = frac(lookup.tileUV * pagesPerSide);
		float2 tileBorder = min(lookup.tileUV, 1.f - lookup.tileUV);
		float2 pageBorder = min(pageUV, 1.f - pageUV);
		if (any(tileBorder < 0.01f))
		{
			color = pending ? float3(1.f, 0.9f, 0.f) : color * 0.15f;
		}
		else if (any(pageBorder < 0.015f))
		{
			color *= 0.55f;
		}
		return color * (0.35f + 0.65f * saturate(dot(surface.normalWS, incidence.toLightWS)));
	}
	return float3(0.08f, 0.08f, 0.08f);
}

//ShadowFactor: the share of the direct light reaching the surface that its shadows let through, white to black, weighted by each
//light's irradiance (only _DEBUG.Shadows.Light when set). Dark blue where no light reaches
float3 shadowFactorDebugColor(LitSurface surface, uint2 pixel)
{
	float weighted = 0.f;
	float total = 0.f;
	FroxelLights lights = beginFroxelLights(pixel, getViewDistance(surface.positionWS), g_lighting.lightCount);
	uint slot;
	while (nextFroxelLight(lights, slot))
	{
		uint lightIndex = getVisibleLightIndex(slot);
		if (g_lighting.debugShadowLight != ~0u && lightIndex != g_lighting.debugShadowLight)
		{
			continue;
		}
		RealtimeLightGPU light = g_realtimeLights[lightIndex];
		RealtimeLightIncidence incidence = evaluateRealtimeLight(light, surface.positionWS);
		float NdotL = dot(surface.normalWS, incidence.toLightWS);
		if (NdotL <= 0.f || all(incidence.irradiance <= 0.f))
		{
			continue;
		}
		float weight = dot(incidence.irradiance, float3(0.2126f, 0.7152f, 0.0722f)) * NdotL;
		float visibility = (light.flags & REALTIME_LIGHT_FLAG_CAST_SHADOW) != 0 ? shadowVisibility(lightIndex, light, surface) : 1.f;
		weighted += weight * visibility;
		total += weight;
	}
	return total > 0.f ? (weighted / total).xxx : float3(0.03f, 0.04f, 0.12f);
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
uint countLightsReaching(float3 positionWS, uint2 pixel)
{
	uint count = 0;
	FroxelLights lights = beginFroxelLights(pixel, getViewDistance(positionWS), g_lighting.lightCount);
	uint slot;
	while (nextFroxelLight(lights, slot))
	{
		if (any(evaluateRealtimeLight(g_realtimeLights[getVisibleLightIndex(slot)], positionWS).irradiance > 0.f))
		{
			++count;
		}
	}
	return count;
}

//the lights in the surface's froxel, tile borders dark
float3 froxelLightsDebugColor(float3 positionWS, uint2 pixel)
{
	uint count = 0;
	FroxelLights lights = beginFroxelLights(pixel, getViewDistance(positionWS), g_lighting.lightCount);
	uint slot;
	while (nextFroxelLight(lights, slot))
	{
		++count;
	}
	return lightCountToHeat(count) * (any(pixel % LIGHT_GRID_TILE_SIZE == 0) ? 0.5f : 1.f);
}

ShadingTargets makeUnlitTargets(float3 color)
{
	ShadingTargets targets;
	targets.diffuse = 0.f;
	targets.specular = float4(color, 1.f);
	targets.info = 0;
	return targets;
}

//fresnel: average over the visible normals. Light that is reflected a second time is multiplied with it again, like in getEnergyCompensationTurquin
float3 getReflectedShare(float3 fresnel, float dirAlbedoNoFresnel)
{
	return fresnel * lerp(fresnel, 1.f, dirAlbedoNoFresnel);
}

//Share of the light from the reflected directions that gets to the camera, without the diffuse layer. The same as evaluateSurface for light from
//everywhere
float3 getReflectance(SurfaceSamplingContext context, SurfaceLayers layers)
{
	SurfaceDefinition material = context.surfaceDef;
	float cosTheta = context.precalculatedSurfaceData.woBase.y;
	float dielectricAmount = (1.f - material.metalness) * material.specularAmount;
	float3 reflectance = 0.f;
	if (dielectricAmount > 0.f)
	{
		//this table multiplies all light only once, so it contains the average
		float fresnel = getSSMSDirectionalAlbedo(layers.specular.etaR, cosTheta, material.roughness);
		reflectance += dielectricAmount * getReflectedShare(fresnel, layers.specular.dirAlbedoWo);
	}
	if (material.metalness > 0.f)
	{
		//the average of (1 - cos)^5 in fresnelSchlick over the visible normals, fitted to its integral. At most 0.05 off
		float grazing = pow(saturate(1.f - cosTheta), 5.f * exp(-1.2f * material.roughness)) / (1.f + 22.f * pow(material.roughness, 2.45f));
		float3 fresnel = lerp(layers.conductor.color0, layers.conductor.color1, grazing);
		reflectance += material.metalness * getReflectedShare(fresnel, layers.conductor.dirAlbedoWo);
	}
	return reflectance;
}

//the same from every angle
float3 getConstantReflectance(SurfaceDefinition material)
{
	float dielectric = g_gi.mode == GI_MODE_OFF ? 0.04f : 0.04f * material.specularAmount;
	return lerp(dielectric.xxx, material.albedo, material.metalness);
}

//diffuse: without the albedo
void fetchIndirectLight(LitSurface surface, uint2 pixel, float3 toViewWS, float3 reflectance, out float3 diffuse, out float3 specular)
{
	SurfaceDefinition material = surface.material;
	if (g_gi.mode == GI_MODE_OFF)
	{
		float ambient = g_lighting.ambient * surface.ambientOcclusion;
		diffuse = ambient;
		specular = reflectance * ambient;
		return;
	}
	float3 indirect = g_giLight.Load(int3(pixel, 0)).rgb * surface.ambientOcclusion;
	float3 lightDirection = unpackGIDirection(g_giDirection.Load(int3(pixel, 0)));
	diffuse = indirect * giDirectionRatio(lightDirection, surface.normalWS, material.baseLayerNormal);
	specular = reflectance * indirect * giDirectionRatio(lightDirection, surface.normalWS, reflect(-toViewWS, material.baseLayerNormal));
}

ShadingTargets shade(LitSurface surface, uint instanceIndex, uint2 pixel, float3 toViewWS)
{
	SurfaceDefinition material = surface.material;
	SurfaceSamplingContext context = makeSurfaceEvaluationContext(material, 1.f, 1.f, toViewWS, true);
	SurfaceLayers layers = makeSurfaceLayers(context);

	bool reflectionsEnabled = g_lighting.reflectionsEnabled != 0;
	float3 reflectance = reflectionsEnabled ? getReflectance(context, layers) : getConstantReflectance(material);
	float3 diffuse;
	float3 specular;
	fetchIndirectLight(surface, pixel, toViewWS, reflectance, diffuse, specular);

	ShadingInfo info;
	info.albedo = material.albedo;
	info.diffuseWeight = getDiffuseLayerWeight(context, layers);
	bool scatters = info.diffuseWeight > 0.f && material.subsurfaceAmount > 0.f && any(material.subsurfaceRadius > 0.f);
	info.subsurfaceId = scatters ? instanceIndex + 1 : 0;
	info.ambientOcclusion = surface.ambientOcclusion;
	info.normalWS = material.baseLayerNormal;
	info.reflectance = reflectionsEnabled ? reflectance : 0.f;
	info.roughness = material.roughness;
	ShadingTargets targets;
	targets.info = packShadingInfo(info);
	specular *= 1.f - reflectionWeight(unpackShadingInfo(targets.info), g_lighting.reflectionMaxRoughness);

	specular += material.emissive;
	FroxelLights lights = beginFroxelLights(pixel, getViewDistance(surface.positionWS), g_lighting.lightCount);
	uint slot;
	while (nextFroxelLight(lights, slot))
	{
		uint lightIndex = getVisibleLightIndex(slot);
		RealtimeLightGPU light = g_realtimeLights[lightIndex];
		RealtimeLightIncidence incidence = evaluateRealtimeLight(light, surface.positionWS);
		float NdotL = dot(material.baseLayerNormal, incidence.toLightWS);
		bool facesLight = NdotL > 0.f && dot(material.geometryNormal, incidence.toLightWS) > 0.f;
		if (!facesLight || all(incidence.irradiance <= 0.f))
		{
			continue;
		}
		if ((light.flags & REALTIME_LIGHT_FLAG_CAST_SHADOW) != 0)
		{
			incidence.irradiance *= shadowVisibility(lightIndex, light, surface);
		}
		diffuse += incidence.irradiance * NdotL * INVPI;
		specular += evaluateSurface(context, layers, toViewWS, incidence.toLightWS, EVALUATE_FLAGS_NO_DIFFUSE).weight * incidence.irradiance;
	}

	targets.diffuse = float4(diffuse, 1.f);
	targets.specular = float4(specular, 1.f);
	return targets;
}

ShadingTargets main(Input input)
{
	uint4 visibility = g_visibility.Load(int3(input.pos.xy, 0));
	//the visibility uv's screen derivatives pick the texture mips, taken before any divergence. Wrong at triangle edges
	MaterialUV uv;
	uv.uv = asfloat(visibility.zw);
	uv.uvDx = ddx(uv.uv);
	uv.uvDy = ddy(uv.uv);

	bool lightCountView = g_lighting.debugView == REALTIME_DEBUG_VIEW_LIGHT_COUNT;
	bool froxelLightsView = g_lighting.debugView == REALTIME_DEBUG_VIEW_FROXEL_LIGHTS;
	bool shadowTilesView = g_lighting.debugView == REALTIME_DEBUG_VIEW_SHADOW_TILES;
	bool shadowAtlasView = g_lighting.debugView == REALTIME_DEBUG_VIEW_SHADOW_ATLAS;
	bool shadowFactorView = g_lighting.debugView == REALTIME_DEBUG_VIEW_SHADOW_FACTOR;
	float3 insetColor;
	if (shadowAtlasView && shadowPoolInset(input.pos.xy, insetColor))
	{
		return makeUnlitTargets(insetColor);
	}
	float3 viewDir = viewRayDirection(input.pos.xy);
	if (visibility.x == 0)
	{
		if (lightCountView || froxelLightsView || shadowTilesView || shadowAtlasView || shadowFactorView)
		{
			return makeUnlitTargets(float3(0.05f, 0.05f, 0.05f));
		}
		return makeUnlitTargets(g_gi.mode == GI_MODE_OFF ? SKY_TINT * g_lighting.ambient : giEnvironment(viewDir));
	}

	uint2 pixel = (uint2)input.pos.xy;
	LitSurface surface = fetchSurface(visibility, uv, viewDir);
	if (lightCountView)
	{
		return makeUnlitTargets(lightCountToHeat(countLightsReaching(surface.positionWS, pixel)));
	}
	if (froxelLightsView)
	{
		return makeUnlitTargets(froxelLightsDebugColor(surface.positionWS, pixel));
	}
	if (shadowFactorView)
	{
		return makeUnlitTargets(shadowFactorDebugColor(surface, pixel));
	}
	if (shadowTilesView || shadowAtlasView)
	{
		return makeUnlitTargets(shadowDebugColor(surface, pixel, shadowAtlasView));
	}
	return shade(surface, getVisibilityInstanceIndex(visibility), pixel, -viewDir);
}
