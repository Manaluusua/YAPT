#ifndef SHADOW_COMMON_HLSL_INCL
#define SHADOW_COMMON_HLSL_INCL

#include "realtime/shadowTypes.h"
#include "realtime/realtimeLights.hlsl"

//keep in sync with ShadowViewGPU in ShadowViewManager.h
struct ShadowViewGPU
{
	float4x4 worldToLight; //light space: z along the emission direction, perspective views have the light at the origin
	float4 params; //directional: x tile size in world units, y depth scale. perspective: x tan of the half field of view, y near plane, z far plane
	int2 gridOrigin; //directional: light space tile coordinate of the grid's first tile
	uint tilesPerAxis;
	uint firstTile; //slot of the view's first tile in the tile table
	uint type; //SHADOW_VIEW_TYPE_*
	uint lightIndex;
	uint serial; //changes whenever what the view's tiles show changes
	uint layout; //changes whenever the light gets other view or tile slots
	uint firstView; //the light's block of view slots
	uint viewsPerPose;
	uint pose; //the one of the light's two poses it belongs to
	uint pad;
};

//this frame's views of both poses of every light (ShadowPoseStage), slots not in use have no tiles
StructuredBuffer<ShadowViewGPU> g_shadowViews : register(t28, space0);
//per light: first view, views per pose (0 without shadows)
StructuredBuffer<uint2> g_lightShadowViews : register(t29, space0);
ByteAddressBuffer g_shadowPoseStates : register(t59, space0); //SHADOW_POSE_STATE_SIZE_IN_BYTES per view slot

//first view and view count of one of a light's poses
uint2 shadowPoseViews(uint2 lightViews, uint pose)
{
	return uint2(lightViews.x + pose * lightViews.y, lightViews.y);
}

uint4 loadShadowPoseState(uint2 lightViews)
{
	return lightViews.y != 0 ? g_shadowPoseStates.Load4(lightViews.x * SHADOW_POSE_STATE_SIZE_IN_BYTES) : uint4(0, 0, 0, 0);
}

//the pose whose pages receivers ask for: the one being rendered if there is one
uint2 requestedShadowViews(uint lightIndex)
{
	uint2 lightViews = g_lightShadowViews[lightIndex];
	uint4 state = loadShadowPoseState(lightViews);
	return shadowPoseViews(lightViews, state.z != 0 ? 1 - state.y : state.y);
}

//the complete one
uint2 sampledShadowViews(uint lightIndex)
{
	uint2 lightViews = g_lightShadowViews[lightIndex];
	return shadowPoseViews(lightViews, loadShadowPoseState(lightViews).y);
}

//where a perspective view's light is
float3 shadowViewOrigin(ShadowViewGPU view)
{
	float4x4 m = view.worldToLight;
	return -(m[0].xyz * m[0].w + m[1].xyz * m[1].w + m[2].xyz * m[2].w);
}

struct ShadowTileLookup
{
	bool valid;
	uint tileIndex; //in the tile table
	float2 tileUV; //position inside the tile, [0, 1)
	float tileExtentWS; //world size of the tile's side at the position
	uint key; //what the tile slot shows within its view: directional the tile coordinate, the same slot always means the same tile otherwise
	uint serial; //the view's
};

//the view a position falls into. Directional: the finest clipmap level whose grid still contains it, from the distance to
//the camera (a level reaches half its extent minus the one tile the grid's snapping can shift). Point: the cube face of the
//major axis, in the order +X, -X, +Y, -Y, +Z, -Z. The views can show an earlier pose of the light, so its position comes from them
bool selectShadowView(uint2 lightViews, bool directional, float3 positionWS, float3 cameraPositionWS, out uint viewIndex)
{
	viewIndex = lightViews.x;
	if (lightViews.y == 0)
	{
		return false;
	}
	if (directional)
	{
		ShadowViewGPU firstLevel = g_shadowViews[lightViews.x];
		float firstLevelReach = firstLevel.params.x * (firstLevel.tilesPerAxis * 0.5f - 1.f);
		float distance = length(positionWS - cameraPositionWS);
		uint level = distance <= firstLevelReach ? 0u : (uint)ceil(log2(distance / firstLevelReach));
		viewIndex += level;
		return level < lightViews.y;
	}
	if (lightViews.y == 6)
	{
		float3 d = positionWS - shadowViewOrigin(g_shadowViews[lightViews.x]);
		float3 a = abs(d);
		uint axis = a.x >= a.y && a.x >= a.z ? 0u : (a.y >= a.z ? 1u : 2u);
		viewIndex += axis * 2 + (d[axis] < 0.f ? 1u : 0u);
	}
	return true;
}

ShadowTileLookup lookupShadowTile(ShadowViewGPU view, float3 positionWS)
{
	ShadowTileLookup result = (ShadowTileLookup)0;
	float3 positionLS = mul(view.worldToLight, float4(positionWS, 1.f)).xyz;
	int grid = (int)view.tilesPerAxis;
	if (view.type == SHADOW_VIEW_TYPE_DIRECTIONAL)
	{
		float tileSize = view.params.x;
		float2 tileCoordinate = positionLS.xy / tileSize;
		int2 tile = (int2)floor(tileCoordinate);
		int2 gridTile = tile - view.gridOrigin;
		if (any(gridTile < 0) || any(gridTile >= grid))
		{
			return result;
		}
		int2 slot = ((tile % grid) + grid) % grid;
		result.valid = true;
		result.key = (uint(tile.x) & 0xFFFFu) | (uint(tile.y) << 16);
		result.serial = view.serial;
		result.tileIndex = view.firstTile + (uint)(slot.y * grid + slot.x);
		result.tileUV = tileCoordinate - tile;
		result.tileExtentWS = tileSize;
		return result;
	}

	float tanHalfFov = view.params.x;
	if (positionLS.z <= view.params.y)
	{
		return result;
	}
	//up to rounding receivers are inside the view, except for a spot light that has moved on from the pose
	float2 ndc = positionLS.xy / (positionLS.z * tanHalfFov);
	if (any(abs(ndc) > 1.001f))
	{
		return result;
	}
	ndc = clamp(ndc, -1.f, 1.f);
	float2 gridCoordinate = (ndc * 0.5f + 0.5f) * grid;
	int2 tile = min((int2)floor(gridCoordinate), grid - 1);
	result.valid = true;
	result.key = 0;
	result.serial = view.serial;
	result.tileIndex = view.firstTile + (uint)(tile.y * grid + tile.x);
	result.tileUV = saturate(gridCoordinate - tile);
	result.tileExtentWS = 2.f * tanHalfFov * positionLS.z / grid;
	return result;
}

struct ShadowTileHeader
{
	uint key;
	uint serial;
	uint activeLevelPlusOne;
	uint pendingLevelPlusOne;
	uint lastRequestedFrame;
};

ShadowTileHeader loadShadowTileHeader(ByteAddressBuffer headers, uint tileIndex)
{
	uint4 a = headers.Load4(tileIndex * SHADOW_TILE_HEADER_SIZE_IN_BYTES);
	ShadowTileHeader header;
	header.key = a.x;
	header.serial = a.y;
	header.activeLevelPlusOne = a.z;
	header.pendingLevelPlusOne = a.w;
	header.lastRequestedFrame = headers.Load(tileIndex * SHADOW_TILE_HEADER_SIZE_IN_BYTES + SHADOW_TILE_HEADER_LAST_REQUESTED_OFFSET);
	return header;
}

//the level the tile's active backing has for the lookup's tile, 0 if it has none or shows something else
uint validActiveLevelPlusOne(ShadowTileHeader header, ShadowTileLookup lookup)
{
	return header.key == lookup.key && header.serial == lookup.serial ? header.activeLevelPlusOne : 0u;
}

//the level a tile works with when receivers ask for a level: a finer backing is kept, unless the pool is so full that levels are biased
uint shadowEffectiveLevelPlusOne(uint requestedLevelPlusOne, uint activeLevelPlusOne, uint levelBias)
{
	return levelBias != 0 ? requestedLevelPlusOne : max(requestedLevelPlusOne, activeLevelPlusOne);
}

uint shadowPageTableAddress(uint tileIndex, uint table, uint pageInTile)
{
	return tileIndex * SHADOW_TILE_PAGE_TABLES_SIZE_IN_BYTES + table * SHADOW_PAGE_TABLE_SIZE_IN_BYTES + pageInTile * 4;
}

uint shadowPageInTile(float2 tileUV, uint levelPlusOne)
{
	uint pagesPerSide = 1u << (max(levelPlusOne, 1u) - 1);
	uint2 page = min((uint2)(tileUV * pagesPerSide), pagesPerSide - 1);
	return page.y * pagesPerSide + page.x;
}

//the level whose texels are at most the receiver's pixel footprint: texelScale = resolution scale / (SHADOW_PAGE_SIZE * the
//angle a pixel subtends)
uint requiredShadowTileLevel(float tileExtentWS, float viewDistance, float texelScale)
{
	float pages = tileExtentWS * texelScale / max(viewDistance, 1e-4f);
	return (uint)clamp(ceil(log2(max(pages, 1.f))), 0.f, (float)SHADOW_MAX_TILE_LEVEL);
}

//depth in the pages (reversed, nearer the light is larger). Directional: 0.5 - light space z * depth scale, fixed in world space so
//cached pages stay valid while the camera moves, casters nearer than its range clamp to 1. Perspective: near / z
float shadowViewDepth(ShadowViewGPU view, float3 positionLS)
{
	return view.type == SHADOW_VIEW_TYPE_DIRECTIONAL ? 0.5f - positionLS.z * view.params.y : view.params.y / positionLS.z;
}

//homogeneous position on the view's tile grid: xy the grid coordinates (in tiles from the grid's first tile) * w, z the depth * w, w
float4 shadowViewGridClip(ShadowViewGPU view, float3 positionLS)
{
	if (view.type == SHADOW_VIEW_TYPE_DIRECTIONAL)
	{
		float2 grid = positionLS.xy / view.params.x - float2(view.gridOrigin);
		return float4(grid, min(shadowViewDepth(view, positionLS), 1.f), 1.f);
	}
	float w = positionLS.z;
	float2 gridW = (positionLS.xy / view.params.x * 0.5f + 0.5f * w) * view.tilesPerAxis;
	return float4(gridW, view.params.y, w);
}

//the tile slot of a grid tile: directional grids are addressed toroidally by the tile's light space coordinate
uint shadowGridTileSlot(ShadowViewGPU view, int2 gridTile)
{
	int grid = (int)view.tilesPerAxis;
	int2 slot = gridTile;
	if (view.type == SHADOW_VIEW_TYPE_DIRECTIONAL)
	{
		int2 tile = gridTile + view.gridOrigin;
		slot = ((tile % grid) + grid) % grid;
	}
	return view.firstTile + (uint)(slot.y * grid + slot.x);
}

//the tile slot a grid tile of the view uses and the key and serial its backing has to have, not valid outside the grid
ShadowTileLookup shadowGridTileLookup(ShadowViewGPU view, int2 gridTile)
{
	ShadowTileLookup result = (ShadowTileLookup)0;
	if (any(gridTile < 0) || any(gridTile >= (int)view.tilesPerAxis))
	{
		return result;
	}
	int2 tile = gridTile + view.gridOrigin;
	result.valid = true;
	result.tileIndex = shadowGridTileSlot(view, gridTile);
	result.key = view.type == SHADOW_VIEW_TYPE_DIRECTIONAL ? (uint(tile.x) & 0xFFFFu) | (uint(tile.y) << 16) : 0u;
	result.serial = view.serial;
	return result;
}

uint shadowPhysicalPageSlice(uint physicalPage)
{
	return physicalPage / SHADOW_POOL_SLICE_PAGES;
}

//the page's first texel in its slice
uint2 shadowPhysicalPageTexel(uint physicalPage)
{
	uint page = physicalPage % SHADOW_POOL_SLICE_PAGES;
	return uint2(page % SHADOW_POOL_SLICE_PAGES_PER_AXIS, page / SHADOW_POOL_SLICE_PAGES_PER_AXIS) * SHADOW_PAGE_SIZE;
}

//the view grid's tiles a world space AABB can cast into, false if none. gridBounds: its extent in grid coordinates
bool shadowCasterGridRect(ShadowViewGPU view, float3 boundsMin, float3 boundsMax, out int4 rect, out float4 gridBounds)
{
	rect = int4(0, 0, -1, -1);
	gridBounds = float4(0.f, 0.f, 0.f, 0.f);
	if (view.tilesPerAxis == 0)
	{
		return false;
	}
	float2 lo = float2(1e30f, 1e30f);
	float2 hi = float2(-1e30f, -1e30f);
	float minZ = 1e30f;
	uint behind = 0;
	for (uint c = 0; c < 8; ++c)
	{
		float3 corner = float3((c & 1) != 0 ? boundsMax.x : boundsMin.x, (c & 2) != 0 ? boundsMax.y : boundsMin.y, (c & 4) != 0 ? boundsMax.z : boundsMin.z);
		float3 positionLS = mul(view.worldToLight, float4(corner, 1.f)).xyz;
		minZ = min(minZ, positionLS.z);
		if (view.type != SHADOW_VIEW_TYPE_DIRECTIONAL && positionLS.z <= view.params.y)
		{
			++behind;
			continue;
		}
		float4 gridClip = shadowViewGridClip(view, positionLS);
		float2 grid = gridClip.xy / gridClip.w;
		lo = min(lo, grid);
		hi = max(hi, grid);
	}
	float gridSize = (float)view.tilesPerAxis;
	if (view.type != SHADOW_VIEW_TYPE_DIRECTIONAL)
	{
		if (behind == 8 || minZ > view.params.z)
		{
			return false;
		}
		if (behind > 0)
		{
			lo = float2(0.f, 0.f);
			hi = float2(gridSize, gridSize);
		}
	}
	if (any(hi < 0.f) || any(lo >= gridSize))
	{
		return false;
	}
	gridBounds = float4(lo, hi);
	rect = int4(clamp((int2)floor(lo), 0, (int)view.tilesPerAxis - 1), clamp((int2)floor(hi), 0, (int)view.tilesPerAxis - 1));
	return true;
}

//the pages of a 2^level side tile in the page rect, bit page.y * 2^level + page.x
uint2 shadowPageRectBits(uint2 lo, uint2 hi, uint pagesPerSide)
{
	uint2 bits = uint2(0, 0);
	uint rowBits = ((1u << (hi.x - lo.x + 1)) - 1) << lo.x;
	for (uint y = lo.y; y <= hi.y; ++y)
	{
		uint first = y * pagesPerSide;
		bits[first >> 5] |= rowBits << (first & 31);
	}
	return bits;
}

//the view and tile at a position among a pose's views, false if the light has no shadows there
bool findShadowTile(uint2 lightViews, RealtimeLightGPU light, float3 positionWS, float3 cameraPositionWS, out ShadowTileLookup lookup)
{
	lookup = (ShadowTileLookup)0;
	if ((light.flags & REALTIME_LIGHT_FLAG_CAST_SHADOW) == 0)
	{
		return false;
	}
	uint viewIndex;
	if (!selectShadowView(lightViews, light.type == LIGHT_TYPE_DIRECTIONAL, positionWS, cameraPositionWS, viewIndex))
	{
		return false;
	}
	lookup = lookupShadowTile(g_shadowViews[viewIndex], positionWS);
	return lookup.valid;
}

#endif
