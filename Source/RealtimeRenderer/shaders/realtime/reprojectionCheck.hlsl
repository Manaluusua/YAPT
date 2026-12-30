#ifndef REALTIME_REPROJECTION_CHECK_HLSL_INCL
#define REALTIME_REPROJECTION_CHECK_HLSL_INCL

#include "realtime/reprojection.hlsl"
#include "realtime/visibilitySurface.hlsl"

//The Reprojection debug view: compares where a pixel was calculated to be in the previous frame with where the previous visibility target
//really shows it

//history accepted: black to white, the error from 0 to 1 pixel
static const float3 REPROJECTION_CHECK_REJECTED = float3(0.f, 1.f, 0.f); //another object was visible there
static const float3 REPROJECTION_CHECK_WRONGLY_ACCEPTED = float3(1.f, 0.f, 0.f); //another object was visible there
static const float3 REPROJECTION_CHECK_WRONGLY_REJECTED = float3(1.f, 1.f, 0.f); //the same triangle was visible there
static const float3 REPROJECTION_CHECK_NO_POSITION = float3(0.f, 0.f, 1.f); //no history, new objects, or outside of the previous screen
static const float3 REPROJECTION_CHECK_NOT_COMPARABLE = float3(0.f, 0.f, 0.2f); //sky, triangle edges, tiny triangles, meshes without uvs

bool showedTriangle(Texture2D<uint4> visibilityHistory, int2 texel, uint4 visibility)
{
	return isOnScreen(texel + 0.5f) && all(visibilityHistory.Load(int3(texel, 0)).xy == visibility.xy);
}

//a neighbour along one axis that showed the triangle, 0 if there is none
int2 findNeighbour(Texture2D<uint4> visibilityHistory, int2 texel, int2 axis, uint4 visibility)
{
	return showedTriangle(visibilityHistory, texel + axis, visibility) ? axis : showedTriangle(visibilityHistory, texel - axis, visibility) ? -axis : 0;
}

//where the previous frame showed the pixel's uv. texel: showed the same triangle
bool findPreviousPosition(Texture2D<float> depthHistory, Texture2D<uint4> visibilityHistory, int2 texel, uint4 visibility, out float2 position)
{
	position = 0.f;
	int2 stepX = findNeighbour(visibilityHistory, texel, int2(1, 0), visibility);
	int2 stepY = findNeighbour(visibilityHistory, texel, int2(0, 1), visibility);
	if (stepX.x == 0 || stepY.y == 0)
	{
		return false;
	}

	int2 texels[3] = { texel, texel + stepX, texel + stepY };
	float2 uvs[3];
	float3 distances;
	[unroll]
	for (uint i = 0; i < 3; ++i)
	{
		uvs[i] = asfloat(visibilityHistory.Load(int3(texels[i], 0)).zw);
		distances[i] = depthToViewDistance(depthHistory.Load(int3(texels[i], 0)), g_realtimeView.prevNearFar.xy);
	}

	//the precision of the uvs has to be enough for a hundredth of a pixel
	const float FLOAT_PRECISION = 1.2e-7f;
	float2 changeX = uvs[1] - uvs[0];
	float2 changeY = uvs[2] - uvs[0];
	float uvPrecision = FLOAT_PRECISION * max(abs(uvs[0].x), abs(uvs[0].y));
	if (abs(changeX.x * changeY.y - changeX.y * changeY.x) <= 100.f * uvPrecision * max(length(changeX), length(changeY)))
	{
		return false;
	}

	//uv / distance and 1 / distance are linear on the screen: the weights of the three texel centers that give the pixel's uv
	float2 uv = asfloat(visibility.zw);
	float3 weights = cross((float3(uvs[0].x, uvs[1].x, uvs[2].x) - uv.x) / distances, (float3(uvs[0].y, uvs[1].y, uvs[2].y) - uv.y) / distances);
	weights /= weights.x + weights.y + weights.z;
	position = texel + 0.5f + stepX * weights.y + stepY * weights.z;
	return true;
}

//judged at the texel closest to the calculated position. displacement: see loadDisplacement.
//visibilityIsComparable: the previous frame's instances and triangles have the same numbers
float3 checkReprojection(float2 pixel, float depth, float4 displacement, uint4 visibility, Texture2D<float> depthHistory, Texture2D<uint4> visibilityHistory, bool visibilityIsComparable)
{
	Reprojection previous = reprojectPixel(pixel, depth, displacement);
	if (!previous.valid)
	{
		return REPROJECTION_CHECK_NO_POSITION;
	}
	if (visibility.x == 0 || !visibilityIsComparable)
	{
		return REPROJECTION_CHECK_NOT_COMPARABLE;
	}

	uint instanceIndex = getVisibilityInstanceIndex(visibility);
	MeshEntryGPU meshEntry = getMeshEntry(getMaterialAndMeshIndicesForInstance(instanceIndex).y);
	VisibilitySurface surface = fetchVisibilitySurface(visibility, meshEntry, getTransformDataForInstance(instanceIndex), viewRayDirection(pixel));
	HistoryTexels history = findHistory(depthHistory, previous, surface.normalWS);
	int2 texel = (int2)previous.pixel;
	int2 offset = texel - history.first;
	bool accepted = history.weights[offset.y * 2 + offset.x] > 0.f;

	uint4 previousVisibility = visibilityHistory.Load(int3(texel, 0));
	if (previousVisibility.x != visibility.x)
	{
		return accepted ? REPROJECTION_CHECK_WRONGLY_ACCEPTED : REPROJECTION_CHECK_REJECTED;
	}
	if (previousVisibility.y != visibility.y)
	{
		return REPROJECTION_CHECK_NOT_COMPARABLE;
	}
	if (!accepted)
	{
		return REPROJECTION_CHECK_WRONGLY_REJECTED;
	}
	float2 position;
	if (!findPreviousPosition(depthHistory, visibilityHistory, texel, visibility, position))
	{
		return REPROJECTION_CHECK_NOT_COMPARABLE;
	}
	return saturate(length(position - previous.pixel));
}

#endif
