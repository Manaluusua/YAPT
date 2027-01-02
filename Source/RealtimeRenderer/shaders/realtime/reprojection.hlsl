#ifndef REALTIME_REPROJECTION_HLSL_INCL
#define REALTIME_REPROJECTION_HLSL_INCL

#include "realtimeCommon.hlsl"
#include "realtime/motionTypes.h"
#include "realtime/surfaceHistory.hlsl"
#include "sharedIncludes/depthConventions.h"

//where a surface point was on the previous frame's screen
struct Reprojection
{
	float2 pixel; //pixel centers at .5 like SV_POSITION. Also filled outside of the screen
	float viewDistance; //along the previous camera's view direction, 0 for the sky
	bool valid; //there is a history, the point has a previous position, and it was in front of the camera and on the screen
};

bool historyIsValid()
{
	return (g_realtimeView.history.x & REALTIME_HISTORY_VALID) != 0;
}

bool haveSurfacesMoved()
{
	return (g_realtimeView.history.x & REALTIME_HISTORY_SURFACES_MOVED) != 0;
}

//false: the previous frame's distances and normals may not be read. findHistory checks this itself
bool surfaceHistoryIsValid()
{
	return (g_realtimeView.history.x & REALTIME_HISTORY_PIXEL_SURFACES) != 0;
}

//xyz: previous minus current world position, w: not 0 without a previous position
float4 loadDisplacement(Texture2D<float4> displacement, int2 pixel)
{
	return haveSurfacesMoved() ? displacement.Load(int3(pixel, 0)) : 0.f;
}

bool isOnScreen(float2 pixel)
{
	return all(pixel >= 0.f) && all(pixel < g_realtimeView.renderResolution.xy);
}

//clipDepth: may be beyond the far plane. viewDistance: the one of this depth, 0 for infinity
Reprojection reprojectClipPosition(float2 pixel, float clipDepth, float viewDistance, float4 displacement)
{
	float4 clip = float4(platformUVToNdc(pixel * g_realtimeView.renderResolution.zw), clipDepth, 1.f);
	//the previous clip position divided by the current view distance
	float4 previous = mul(g_realtimeView.clipToPrevClip, clip);
	if (viewDistance > 0.f)
	{
		previous += mul(g_realtimeView.prevWorldToClip, float4(displacement.xyz, 0.f)) / viewDistance;
	}
	//when nothing moved, previous is clip and this is exactly 0
	float2 motion = platformNdcDeltaToUV((previous.xy - clip.xy * previous.w) / previous.w) * g_realtimeView.renderResolution.xy;

	Reprojection result;
	result.pixel = pixel + motion;
	result.viewDistance = previous.w * viewDistance;
	result.valid = historyIsValid() && displacement.w == 0.f && previous.w > 0.f && isOnScreen(result.pixel);
	return result;
}

//pixel: its center. displacement: see loadDisplacement
Reprojection reprojectPixel(float2 pixel, float depth, float4 displacement)
{
	float2 nearFar = g_realtimeView.nearFar.xy;
	if (depth <= DEPTH_FAR)
	{
		//the projection reaches infinity at a depth slightly below DEPTH_FAR
		return reprojectClipPosition(pixel, -nearFar.x / (nearFar.y - nearFar.x), 0.f, displacement);
	}
	return reprojectClipPosition(pixel, depth, depthToViewDistance(depth, nearFar), displacement);
}

//for a point on the view ray of a pixel, such as an image in a mirror. Any distance > 0
Reprojection reprojectViewDistance(float2 pixel, float viewDistance, float4 displacement)
{
	return reprojectClipPosition(pixel, viewDistanceToDepth(viewDistance, g_realtimeView.nearFar.xy), viewDistance, displacement);
}

//for points that are not pixels, such as ray hits. previousPositionWS: position + displacement
Reprojection reprojectPoint(float3 previousPositionWS)
{
	float4 previous = mul(g_realtimeView.prevWorldToClip, float4(previousPositionWS, 1.f));

	Reprojection result;
	result.pixel = platformNdcToUV(previous.xy / previous.w) * g_realtimeView.renderResolution.xy;
	result.viewDistance = previous.w;
	result.valid = historyIsValid() && previous.w > 0.f && isOnScreen(result.pixel);
	return result;
}

//the texels of the previous frame around a position on its screen
struct HistoryTexels
{
	int2 first; //the four texels are first, first + (1, 0), first + (0, 1) and first + (1, 1)
	float4 weights; //bilinear weights, 0 where another surface was visible. All 0: there is nothing to reuse
};

//world space from the camera, at view distance 1
float3 viewRay(float2 pixel)
{
	return g_realtimeView.viewRays[0].xyz + g_realtimeView.viewRays[1].xyz * pixel.x + g_realtimeView.viewRays[2].xyz * pixel.y;
}

//the opposite, of a vector from the camera: pixel * view distance, and the view distance
float3 projectToPixels(float3 v)
{
	float3 right = g_realtimeView.viewRays[1].xyz;
	float3 down = g_realtimeView.viewRays[2].xyz;
	float viewDistance = -dot(g_realtimeView.worldToView[2].xyz, v);
	float3 fromCorner = v - viewDistance * g_realtimeView.viewRays[0].xyz;
	return float3(dot(fromCorner, right) / dot(right, right), dot(fromCorner, down) / dot(down, down), viewDistance);
}

float3 previousViewRay(float2 pixel)
{
	return g_realtimeView.prevViewRays[0].xyz + g_realtimeView.prevViewRays[1].xyz * pixel.x + g_realtimeView.prevViewRays[2].xyz * pixel.y;
}

//previousSurfaces: the previous frame's texture of RealtimeSurfaceStage. normalWS: the triangle's, not used for the sky
HistoryTexels findHistory(Texture2D<uint2> previousSurfaces, Reprojection previous, float3 normalWS)
{
	float2 position = previous.pixel - 0.5f;
	HistoryTexels history;
	history.first = (int2)floor(position);
	history.weights = 0.f;
	if (!previous.valid || !surfaceHistoryIsValid())
	{
		return history;
	}

	bool sky = previous.viewDistance <= 0.f;
	float3 expected = previousViewRay(previous.pixel) * previous.viewDistance;
	float tolerance = MOTION_PLANE_TOLERANCE * previous.viewDistance / g_realtimeView.prevNearFar.w;
	float2 f = position - history.first;
	float4 weights = float4((1.f - f.x) * (1.f - f.y), f.x * (1.f - f.y), (1.f - f.x) * f.y, f.x * f.y);
	[unroll]
	for (uint i = 0; i < 4; ++i)
	{
		int2 texel = history.first + int2(i & 1, i >> 1);
		if (!isOnScreen(texel + 0.5f))
		{
			continue;
		}
		float viewDistance = loadViewDistance(previousSurfaces, texel);
		bool sameSurface = sky;
		if (viewDistance > 0.f)
		{
			float3 shown = previousViewRay(texel + 0.5f) * viewDistance;
			sameSurface = !sky && abs(dot(shown - expected, normalWS)) < tolerance;
		}
		history.weights[i] = sameSurface ? weights[i] : 0.f;
	}
	return history;
}

#endif
