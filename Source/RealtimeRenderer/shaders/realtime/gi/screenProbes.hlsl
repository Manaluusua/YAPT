#ifndef GI_SCREEN_PROBES_HLSL_INCL
#define GI_SCREEN_PROBES_HLSL_INCL

#include "realtime/gi/giResources.hlsl"

//Screen probes: points on visible surfaces that know how much light arrives from which direction, as spherical harmonics (SH) in world space.
//The screen is divided into tiles of GIConstants::probeSpacing pixels. A tile has one probe, borrows the one of a neighbour, or shows only sky.
//Probes stay on their surface when the camera or the surface moves, and get into other tiles this way. See ScreenProbeStage

struct ScreenProbe
{
	float3 positionWS;
	uint normal; //interpolated, packNormal
	uint triangleNormal; //packNormal
	uint pixel; //x | y << 16. GI_PROBE_BORROWED: index of the other probe
	uint updates; //0: the tile has no probe yet, GI_PROBE_SKY: it doesn't need one, GI_PROBE_BORROWED: it uses the one of another tile
	uint lastUpdate; //lower 16 bits of its GIConstants::frame | number of the update << 16
};

//radiance. The order of the coefficients is the one of getShBasis, 3 colors each
struct ProbeLight
{
	float coefficients[GI_PROBE_COEFFICIENTS];
	float variance; //of the light value for the probe's normal in one update, squared distance in RGB
	float varianceUpdates; //that the variance is made from. An average that starts again keeps them
	uint deviation; //packNormal of the difference between the last update and the average, 0 if noise explains it
	float movingShare; //of the rays, that hit something that moves. Averaged like the light
};

//The light of the probe and its neighbours, for pixels: half floats, multiplied with the cosine lobe. The sum over the coefficients times the
//basis of a normal is the light value
struct ProbePixelLight
{
	uint coefficients[(GI_PROBE_COEFFICIENTS + 1) / 2];
};

static const uint SH_COUNT = 9;
static const float SH_BASIS_0 = 0.282094792f;
static const float SH_BASIS_1 = 0.488602512f;
//irradiance / PI
static const float SH_COSINE_LOBE[SH_COUNT] = { 1.f, 2.f / 3.f, 2.f / 3.f, 2.f / 3.f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f };

struct ShBasis
{
	float values[SH_COUNT];
};

ShBasis getShBasis(float3 d)
{
	ShBasis basis;
	basis.values[0] = SH_BASIS_0;
	basis.values[1] = SH_BASIS_1 * d.x;
	basis.values[2] = SH_BASIS_1 * d.y;
	basis.values[3] = SH_BASIS_1 * d.z;
	basis.values[4] = 1.092548431f * d.x * d.y;
	basis.values[5] = 1.092548431f * d.y * d.z;
	basis.values[6] = 0.315391565f * (3.f * d.z * d.z - 1.f);
	basis.values[7] = 1.092548431f * d.x * d.z;
	basis.values[8] = 0.546274215f * (d.x * d.x - d.y * d.y);
	return basis;
}

uint2 getProbeTileCount()
{
	return ((uint2)g_realtimeView.renderResolution.xy + g_gi.probeSpacing - 1) / g_gi.probeSpacing;
}

//of blocks with 2^level tiles per side
uint2 getProbeBlockCount(uint level)
{
	return (getProbeTileCount() + (1u << level) - 1) >> level;
}

uint getProbeIndex(uint2 tile)
{
	return tile.y * getProbeTileCount().x + tile.x;
}

//index in the lists of probes
uint getProbeBlockIndex(uint2 block, uint level)
{
	uint first = 0;
	for (uint i = 0; i < level; ++i)
	{
		uint2 count = getProbeBlockCount(i);
		first += count.x * count.y;
	}
	return first + block.y * getProbeBlockCount(level).x + block.x;
}

bool isProbe(ScreenProbe probe)
{
	return probe.updates != 0 && probe.updates < GI_PROBE_BORROWED;
}

uint2 getProbePixel(ScreenProbe probe)
{
	return uint2(probe.pixel & 0xFFFF, probe.pixel >> 16);
}

uint packLastUpdate(uint updateNumber)
{
	return (g_gi.frame & 0xFFFF) | (updateNumber << 16);
}

uint getFramesSinceUpdate(ScreenProbe probe)
{
	return (g_gi.frame - probe.lastUpdate) & 0xFFFF;
}

//Address of an entry in the list of probes that are updated in this frame. The entries are indices of probes
uint getProbeUpdateAddress(uint entry)
{
	return (GI_PROBE_UPDATES_HEADER + entry) * 4;
}

//cosine of 25 degrees. Surfaces whose normals differ more are not the same
static const float MIN_SAME_SURFACE_COSINE = 0.906f;

static const float GI_MAX_HALF = 65504.f;
static const uint PROBE_RAY_NEEDS_CELL = 1u << 30;
static const uint PROBE_RAY_HITS_MOVING = 1u << 31;

//What the resolve needs from a ray: x: cell where it hits, or GI_NO_CELL, y: roots of the albedo, 10 bits each, PROBE_RAY_NEEDS_CELL if any of it
//is not black, and PROBE_RAY_HITS_MOVING, z and w: light that doesn't come from the cell, half floats
uint4 packProbeRayRecord(uint cell, float3 albedo, float3 light, bool hitsMoving)
{
	uint3 roots = (uint3)round(sqrt(saturate(albedo)) * 1023.f);
	uint3 halfs = f32tof16(min(light, GI_MAX_HALF));
	uint flags = (any(albedo > 0.f) ? PROBE_RAY_NEEDS_CELL : 0) | (hitsMoving ? PROBE_RAY_HITS_MOVING : 0);
	return uint4(cell, roots.x | (roots.y << 10) | (roots.z << 20) | flags, halfs.x | (halfs.y << 16), halfs.z);
}

float3 getProbeRayAlbedo(uint4 record)
{
	float3 roots = float3(record.y & 0x3FF, (record.y >> 10) & 0x3FF, (record.y >> 20) & 0x3FF) / 1023.f;
	return roots * roots;
}

float3 getProbeRayLight(uint4 record)
{
	return f16tof32(uint3(record.z & 0xFFFF, record.z >> 16, record.w));
}

//And from a sampled emitter: its light, which is never negative, so the sign of the first number tells whether something that moves is in front of it
uint4 packProbeEmitterRecord(float3 light, float3 toEmitterWS, bool hitsMoving)
{
	return uint4(asuint(light) | uint3(hitsMoving ? PROBE_RAY_HITS_MOVING : 0, 0, 0), packNormal(toEmitterWS));
}

float3 getProbeEmitterLight(uint4 record)
{
	return asfloat(uint3(record.x & ~PROBE_RAY_HITS_MOVING, record.yz));
}

//Direction of a ray of this frame's update, always above the triangle. The records don't contain it, so the trace and the resolve both call this
float3 getProbeRayDirection(uint probeIndex, ScreenProbe probe, uint ray)
{
	float3 normalWS = unpackNormal(probe.normal);
	float3 triangleNormalWS = unpackNormal(probe.triangleNormal);
	//evenly spread over the updates of a probe (R2 sequence)
	uint seed = hash(probeIndex * GI_PROBE_RAYS + ray);
	float2 inField = uintToFloat01(uint2(seed, hash(seed)) + (probe.lastUpdate >> 16) * uint2(3242174889u, 2447445414u));
	float2 square = (uint2(ray % GI_PROBE_RAY_GRID_SIZE, ray / GI_PROBE_RAY_GRID_SIZE) + inField) * (2.f / GI_PROBE_RAY_GRID_SIZE) - 1.f;

	//from the square to the disk (Shirley and Chiu), and up to the hemisphere. Both keep the ratio of areas
	bool isWide = abs(square.x) > abs(square.y);
	float radius = isWide ? square.x : square.y;
	float angle = isWide ? PI_OVER_4 * square.y / square.x : (square.y != 0.f ? PI_OVER_2 - PI_OVER_4 * square.x / square.y : 0.f);
	float2 disk = radius * float2(cos(angle), sin(angle));
	float radiusSqr = radius * radius;
	float3 local = float3(disk * sqrt(2.f - radiusSqr), 1.f - radiusSqr);

	float3 tangent;
	float3 bitangent;
	constructVectorBase(normalWS, tangent, bitangent);
	float3 directionWS = normalize(tangent * local.x + bitangent * local.y + normalWS * local.z);
	float height = dot(directionWS, triangleNormalWS);
	return height < 0.f ? directionWS - 2.f * height * triangleNormalWS : directionWS;
}

//How much a probe says about a surface: 0 if it is further away from the surface's plane than tolerance
float getProbePlaneWeight(ScreenProbe probe, float3 positionWS, float3 normalWS, float tolerance)
{
	return saturate(1.f - abs(dot(probe.positionWS - positionWS, normalWS)) / tolerance);
}

//size of a tile at this distance
float getProbeTileSize(float viewDistance)
{
	float2 pixelsPerUnit = getPixelsPerUnit(viewDistance);
	return g_gi.probeSpacing / min(pixelsPerUnit.x, pixelsPerUnit.y);
}

#endif
