#ifndef GI_WORLD_CACHE_HLSL_INCL
#define GI_WORLD_CACHE_HLSL_INCL

#include "realtime/gi/giResources.hlsl"

//The world cache stores the light that arrives at small pieces of surface. A cell stands for the surfaces within a cube of the world that face
//one of six sides. Cubes further away from the camera are larger, its direction makes no difference.
//sampleWorldCache only reads, for that define GI_CACHE_READ_ONLY. requestCacheCell also creates cells and asks for updates

struct CacheCell
{
	float3 positionWS; //of whoever asked first in the frame, the rays of the cell start there
	uint normal; //of the triangle, packNormal
	float3 directLight; //light value from point, spot and directional lights
	uint directUpdates; //0: the cell has no light yet
	float3 indirectLight; //light value from everything else, also the direct light of emissive meshes and the environment
	uint indirectUpdates;
	uint updateFrame; //GIConstants::frame
	float movingShare; //of the rays, that hit something that moves. Averaged like the light
	uint2 pad;
};

#ifdef GI_CACHE_READ_ONLY
ByteAddressBuffer g_cacheKeys : register(t86, space0);
ByteAddressBuffer g_cacheRequestFrames : register(t87, space0);
StructuredBuffer<CacheCell> g_cacheCells : register(t88, space0);
#else
RWByteAddressBuffer g_cacheKeys : register(u86, space0); //uint per cell: hash of its key, 0 if it is free
RWByteAddressBuffer g_cacheRequestFrames : register(u87, space0); //uint per cell: 2 * frame of the last request + GI_CACHE_REQUEST_*
RWStructuredBuffer<CacheCell> g_cacheCells : register(u88, space0);
RWByteAddressBuffer g_cacheState : register(u89, space0); //GI_CACHE_STATE_*
RWByteAddressBuffer g_cacheRequests : register(u90, space0); //GI_CACHE_LIST_*
#endif

static const float GI_CACHE_SURFACE_OFFSET = 0.29f;
static const uint GI_CACHE_LOOKUP_LEVELS = 3;

struct CacheKey
{
	int3 cube;
	int level; //the cube has a size of 2^level
	uint side; //main axis of the normal * 2, + 1 if it is negative
};

float calculateCacheCellSize(int level)
{
	return asfloat((uint)(level + 127) << 23);
}

int calculateCacheLevel(float3 positionWS)
{
	float viewDistance = max(distance(positionWS, g_realtimeView.cameraPositionWS.xyz), GI_CACHE_MIN_DISTANCE * g_realtimeView.nearFar.x);
	return (int)(asuint(viewDistance * g_gi.cacheCellScale) >> 23) - 127;
}

uint getMainAxis(float3 normalWS)
{
	float3 size = abs(normalWS);
	return size.x >= size.y ? (size.x >= size.z ? 0 : 2) : (size.y >= size.z ? 1 : 2);
}

//normalWS: of the triangle, on the side that is lit
CacheKey makeCacheKey(float3 positionWS, float3 normalWS, int level)
{
	uint axis = getMainAxis(normalWS);
	float cubeSize = calculateCacheCellSize(level);

	CacheKey key;
	key.level = level;
	key.side = axis * 2 + (normalWS[axis] < 0.f ? 1 : 0);
	//surfaces often lie exactly on the border between two cubes, where rounding would decide
	positionWS[axis] += (normalWS[axis] < 0.f ? -GI_CACHE_SURFACE_OFFSET : GI_CACHE_SURFACE_OFFSET) * cubeSize;
	key.cube = (int3)floor(positionWS / cubeSize);
	return key;
}

uint hashCacheKey(CacheKey key, uint seed)
{
	uint result = hash(seed + key.side + (uint)(key.level + 128) * 8);
	result = hash(result + (uint)key.cube.x);
	result = hash(result + (uint)key.cube.y);
	return hash(result + (uint)key.cube.z);
}

uint getFirstCellOfBucket(CacheKey key)
{
	return (hashCacheKey(key, 0x5BD1E995u) % GI_CACHE_BUCKET_COUNT) * GI_CACHE_BUCKET_SIZE;
}

//never 0. Two keys of a bucket share one only with a probability of 2^-32
uint calculateKeyHash(CacheKey key)
{
	return max(hashCacheKey(key, 0x9E3779B9u), 1u);
}

//Bits of the bucket's cells that have this key hash, and of the ones that are free
uint findInBucket(uint firstCell, uint keyHash, out uint freeCells)
{
	uint found = 0;
	freeCells = 0;
	for (uint i = 0; i < GI_CACHE_BUCKET_SIZE; i += 4)
	{
		uint4 keys = g_cacheKeys.Load4((firstCell + i) * 4);
		found |= dot((uint4)(keys == keyHash), uint4(1, 2, 4, 8)) << i;
		freeCells |= dot((uint4)(keys == 0), uint4(1, 2, 4, 8)) << i;
	}
	return found;
}

//GI_NO_CELL without one
uint findCacheCell(CacheKey key)
{
	uint firstCell = getFirstCellOfBucket(key);
	uint freeCells;
	uint found = findInBucket(firstCell, calculateKeyHash(key), freeCells);
	return found != 0 ? firstCell + firstbitlow(found) : GI_NO_CELL;
}

struct CacheLight
{
	float3 directLight; //of point, spot and directional lights. The lighting pass adds it for visible surfaces on its own
	float3 indirectLight;
	uint updates; //0: nothing is known here
};

CacheLight loadCacheLight(uint cell)
{
	CacheLight light = (CacheLight)0;
	if (cell != GI_NO_CELL)
	{
		light.directLight = g_cacheCells[cell].directLight;
		light.indirectLight = g_cacheCells[cell].indirectLight;
		light.updates = g_cacheCells[cell].directUpdates;
	}
	return light;
}

//The light that arrives at a surface, times the albedo it is what the surface reflects. Tries larger cells if there is none, or none with light.
//Cells that nobody asked for in a while are left out, because they are no longer updated
CacheLight sampleWorldCache(float3 positionWS, float3 normalWS)
{
	int level = calculateCacheLevel(positionWS);
	for (uint i = 0; i < GI_CACHE_LOOKUP_LEVELS; ++i)
	{
		uint cell = findCacheCell(makeCacheKey(positionWS, normalWS, level + (int)i));
		if (cell != GI_NO_CELL && g_cacheRequestFrames.Load(cell * 4) / 2 + GI_CACHE_SHORT_RETENTION_FRAMES >= g_gi.frame)
		{
			CacheLight light = loadCacheLight(cell);
			if (light.updates > 0)
			{
				return light;
			}
		}
	}
	return (CacheLight)0;
}

//Another point of the same plane. offset: along the two axes of the cells that are not the main axis of the normal
float3 moveAlongCacheSurface(float3 positionWS, float3 normalWS, float2 offset)
{
	uint axis = getMainAxis(normalWS);
	uint2 sides = uint2((axis + 1) % 3, (axis + 2) % 3);
	positionWS[sides.x] += offset.x;
	positionWS[sides.y] += offset.y;
	positionWS[axis] -= (offset.x * normalWS[sides.x] + offset.y * normalWS[sides.y]) / normalWS[axis];
	return positionWS;
}

//Between the middles of the four cells around the position, without the unknown ones. Shows no edges of cells
CacheLight interpolateWorldCache(float3 positionWS, float3 normalWS)
{
	float cellSize = calculateCacheCellSize(calculateCacheLevel(positionWS));
	uint axis = getMainAxis(normalWS);
	float2 position = float2(positionWS[(axis + 1) % 3], positionWS[(axis + 2) % 3]) / cellSize - 0.5f;
	float2 first = floor(position);
	float2 f = position - first;
	CacheLight sum = (CacheLight)0;
	float weightSum = 0.f;
	for (uint i = 0; i < 4; ++i)
	{
		float2 corner = float2(i & 1, i >> 1);
		float2 weights = lerp(1.f - f, f, corner);
		CacheLight light = sampleWorldCache(moveAlongCacheSurface(positionWS, normalWS, (first + corner - position) * cellSize), normalWS);
		float weight = light.updates > 0 ? weights.x * weights.y : 0.f;
		sum.directLight += weight * light.directLight;
		sum.indirectLight += weight * light.indirectLight;
		sum.updates = max(sum.updates, light.updates);
		weightSum += weight;
	}
	sum.directLight /= max(weightSum, 1e-6f);
	sum.indirectLight /= max(weightSum, 1e-6f);
	return sum;
}

#ifndef GI_CACHE_READ_ONLY

uint cacheStateAddress(uint index)
{
	return index * 4;
}

//Takes the light of a cell of another size at the same place, until the first update
void initializeCacheCell(uint cell, float3 positionWS, float3 normalWS, int level)
{
	for (int offset = 1; offset >= -1; offset -= 2)
	{
		uint source = findCacheCell(makeCacheKey(positionWS, normalWS, level + offset));
		if (source != GI_NO_CELL && g_cacheCells[source].directUpdates > 0)
		{
			g_cacheCells[cell].directLight = g_cacheCells[source].directLight;
			g_cacheCells[cell].indirectLight = g_cacheCells[source].indirectLight;
			g_cacheCells[cell].indirectUpdates = min(g_cacheCells[source].indirectUpdates, 1);
			g_cacheCells[cell].updateFrame = g_cacheCells[source].updateFrame;
			g_cacheCells[cell].directUpdates = 1;
			return;
		}
	}
}

//Finds or creates the cell of a surface and asks for an update. GI_NO_CELL if its bucket is full. levelsCoarser: 1 for a cell of twice the size,
//and so on. requestType: GI_CACHE_REQUEST_*. frame: the one that handles the request. What is asked for after giGrantCells belongs to the next one
uint requestCacheCell(float3 positionWS, float3 normalWS, uint levelsCoarser, uint requestType, uint frame)
{
	int level = calculateCacheLevel(positionWS) + (int)levelsCoarser;
	CacheKey key = makeCacheKey(positionWS, normalWS, level);
	uint firstCell = getFirstCellOfBucket(key);
	uint keyHash = calculateKeyHash(key);

	//The whole bucket comes first, because removed cells leave holes in it. Every place is read only once: a cell that another thread adds
	//meanwhile is then either found or still among the free places, where the exchange fails with its key
	uint cell = GI_NO_CELL;
	uint freeCells;
	uint found = findInBucket(firstCell, keyHash, freeCells);
	if (found != 0)
	{
		cell = firstCell + firstbitlow(found);
	}
	else
	{
		while (freeCells != 0 && cell == GI_NO_CELL)
		{
			uint candidate = firstCell + firstbitlow(freeCells);
			freeCells &= freeCells - 1;
			uint previous;
			g_cacheKeys.InterlockedCompareExchange(candidate * 4, 0, keyHash, previous);
			if (previous == 0)
			{
				initializeCacheCell(candidate, positionWS, normalWS, level);
				g_cacheState.InterlockedAdd(cacheStateAddress(GI_CACHE_STATE_USED), 1);
				g_cacheState.InterlockedAdd(cacheStateAddress(GI_CACHE_STATE_CREATED), 1);
			}
			cell = previous == 0 || previous == keyHash ? candidate : GI_NO_CELL;
		}
		if (cell == GI_NO_CELL)
		{
			g_cacheState.InterlockedAdd(cacheStateAddress(GI_CACHE_STATE_NO_ROOM), 1);
			return GI_NO_CELL;
		}
	}

	uint previousRequest;
	g_cacheRequestFrames.InterlockedMax(cell * 4, 2 * frame + requestType, previousRequest);
	if (previousRequest < 2 * frame)
	{
		g_cacheCells[cell].positionWS = positionWS;
		g_cacheCells[cell].normal = packNormal(normalWS);
		uint slot;
		g_cacheRequests.InterlockedAdd(0, 1, slot);
		g_cacheRequests.Store(GI_CACHE_LIST_HEADER_SIZE_IN_BYTES + slot * 4, cell);
	}
	return cell;
}

#endif

#endif
