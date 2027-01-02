#ifndef SCREEN_TRACE_HLSL_INCL
#define SCREEN_TRACE_HLSL_INCL

#include "realtime/reprojection.hlsl"
#include "realtime/reflections/reflectionTypes.h"

//Follows a ray over the screen until it goes behind a visible surface. In pixels and depth a ray is a straight line. Points are vectors from the camera,
//in world space, so that they stay exact far from the origin

Texture2D<uint2> g_pixelSurfaces : register(t99, space0);
Texture2D<float> g_nearestDepths : register(t109, space0); //DepthPyramidBuilder::Type::NEAREST

static const uint SCREEN_TRACE_MAX_STEPS = 128;
//Pixels. Makes sure that a point on the border of two cells counts to the one that the ray enters
static const float SCREEN_TRACE_NUDGE = 0.01f;

struct ScreenTrace
{
	uint end; //SCREEN_RAY_*
	//the rest only for hits
	float2 pixel; //pixel centers at .5
	float distance; //along the ray
	float3 normalWS; //of what it hit
	//always valid
	bool isGuess; //the ray was behind a surface, where it may have hit something that isn't on the screen, or it only hits because surfaces are thick
	uint steps;
};

//start + position * direction
struct ScreenRay
{
	float3 start; //pixel and depth
	float3 direction;
	float end; //the last position on the screen, or at the near or far plane
	bool endsAtFarPlane;
	float viewDistance; //at the start
	float viewDistanceChange; //per unit along the ray
};

//along the ray in world units
float getDistance(ScreenRay ray, float position)
{
	return position * ray.viewDistance / (1.f - position * ray.viewDistanceChange);
}

float getPosition(ScreenRay ray, float distance)
{
	return distance / (ray.viewDistance + distance * ray.viewDistanceChange);
}

//of a vector from the camera: pixel * view distance, and the view distance
float3 projectToPixels(float3 v)
{
	float3 right = g_realtimeView.viewRays[1].xyz;
	float3 down = g_realtimeView.viewRays[2].xyz;
	float viewDistance = -dot(g_realtimeView.worldToView[2].xyz, v);
	float3 fromCorner = v - viewDistance * g_realtimeView.viewRays[0].xyz;
	return float3(dot(fromCorner, right) / dot(right, right), dot(fromCorner, down) / dot(down, down), viewDistance);
}

ScreenRay makeScreenRay(float2 pixel, float viewDistance, float3 directionWS)
{
	float2 nearFar = g_realtimeView.nearFar.xy;
	float3 change = projectToPixels(directionWS);
	ScreenRay ray;
	ray.start = float3(pixel, viewDistanceToDepth(viewDistance, nearFar));
	ray.direction = float3(change.xy - pixel * change.z, -change.z / viewDistance * nearFar.x * nearFar.y / (nearFar.y - nearFar.x));
	ray.viewDistance = viewDistance;
	ray.viewDistanceChange = change.z;

	const float FAR_AWAY = 1e20f;
	float2 borders = select(ray.direction.xy > 0.f, g_realtimeView.renderResolution.xy, 0.f);
	float2 toBorders = select(ray.direction.xy == 0.f, FAR_AWAY, (borders - pixel) / ray.direction.xy);
	float toPlane = ray.direction.z == 0.f ? FAR_AWAY : ((ray.direction.z > 0.f ? DEPTH_NEAR : DEPTH_FAR) - ray.start.z) / ray.direction.z;
	ray.end = min(min(toBorders.x, toBorders.y), toPlane);
	ray.endsAtFarPlane = ray.direction.z < 0.f && ray.end == toPlane;
	return ray;
}

//How far the surface of a pixel can be away from the distance at its center: half of the change to the next pixel. That is the change along the surface's
//plane if a next pixel lies in it too. At the rim of an object none does, and the plane is nearly parallel to the view, so the smaller change counts
float getDistanceRange(int2 pixel, PixelSurface surface)
{
	const float MAX_PLANE_ERROR = 0.25f;
	const float MIN_RANGE = 1e-4f;
	float planeOffset = dot(surface.normalWS, viewRay(pixel + 0.5f)) * surface.viewDistance;
	float range = 0.f;
	for (uint axis = 0; axis < 2; ++axis)
	{
		int2 side = axis == 0 ? int2(1, 0) : int2(0, 1);
		float2 onPlane = planeOffset / float2(dot(surface.normalWS, viewRay(pixel + 0.5f - side)), dot(surface.normalWS, viewRay(pixel + 0.5f + side))) - surface.viewDistance;
		float2 change = float2(loadViewDistance(g_pixelSurfaces, pixel - side), loadViewDistance(g_pixelSurfaces, pixel + side)) - surface.viewDistance;
		bool2 isOnPlane = abs(change - onPlane) < MAX_PLANE_ERROR * abs(onPlane);
		change = abs(change);
		range += any(isOnPlane) ? max(isOnPlane.x ? change.x : 0.f, isOnPlane.y ? change.y : 0.f) : min(min(change.x, change.y), min(abs(onPlane.x), abs(onPlane.y)));
	}
	return (0.5f + 2.f * SCREEN_TRACE_NUDGE) * range + MIN_RANGE * surface.viewDistance;
}

//pixel: where the ray starts, its own surface is never hit. start: the surface there. thickness: surfaces are this thick, relative to their distance
ScreenTrace traceScreen(uint2 startPixel, float3 start, float viewDistance, float3 directionWS, float thickness)
{
	ScreenRay ray = makeScreenRay(startPixel + 0.5f, viewDistance, directionWS);
	float3 inverseDirection = 1.f / select(abs(ray.direction) < 1e-20f, 1e-20f, ray.direction);
	float2 forward = select(ray.direction.xy > 0.f, 1.f, 0.f);
	float2 nudge = (forward * 2.f - 1.f) * SCREEN_TRACE_NUDGE;
	uint2 pyramidSize;
	uint mipCount;
	g_nearestDepths.GetDimensions(0, pyramidSize.x, pyramidSize.y, mipCount);

	ScreenTrace result = (ScreenTrace)0;
	float2 exits = (startPixel + forward - ray.start.xy) * inverseDirection.xy;
	float position = min(exits.x, exits.y);
	uint level = 0; //0: the pixels, otherwise a mip + 1
	for (; result.steps < SCREEN_TRACE_MAX_STEPS && position < ray.end; ++result.steps)
	{
		float2 pixel = ray.start.xy + position * ray.direction.xy + nudge;
		if (level > 0)
		{
			float2 pixelsPerCell = g_realtimeView.renderResolution.xy / max(pyramidSize >> (level - 1), 1u);
			float2 cell = floor(pixel / pixelsPerCell);
			exits = ((cell + forward) * pixelsPerCell - ray.start.xy) * inverseDirection.xy;
			float exit = min(min(exits.x, exits.y), ray.end);
			float nearest = g_nearestDepths.Load(int3(cell, level - 1));
			if (ray.start.z + (ray.direction.z < 0.f ? exit : position) * ray.direction.z > nearest)
			{
				position = exit;
				level = min(level + 1, mipCount);
			}
			else
			{
				//up to where the ray can reach a surface of the cell
				position = ray.direction.z < 0.f ? max(position, (nearest - ray.start.z) * inverseDirection.z) : position;
				--level;
			}
			continue;
		}

		int2 cell = (int2)floor(pixel);
		exits = (cell + forward - ray.start.xy) * inverseDirection.xy;
		float exit = min(min(exits.x, exits.y), ray.end);
		PixelSurface surface = loadPixelSurface(g_pixelSurfaces, cell);
		level = 1;
		if (surface.viewDistance > 0.f)
		{
			//against the plane of the surface
			float planeOffset = dot(viewRay(cell + 0.5f) * surface.viewDistance - start, surface.normalWS);
			float approach = dot(directionWS, surface.normalWS);
			if (getDistance(ray, exit) * approach < planeOffset)
			{
				level = 0;
				if (approach < 0.f)
				{
					//a ray that was behind the surface before it got to this pixel hits it here
					float hitDistance = max(getDistance(ray, position), planeOffset / approach);
					float behind = abs(ray.viewDistance + hitDistance * ray.viewDistanceChange - surface.viewDistance);
					float range = getDistanceRange(cell, surface);
					if (behind < thickness * surface.viewDistance + range)
					{
						result.end = SCREEN_RAY_HIT;
						result.isGuess = result.isGuess || behind > range;
						result.distance = hitDistance;
						result.pixel = ray.start.xy + getPosition(ray, hitDistance) * ray.direction.xy;
						result.normalWS = surface.normalWS;
						return result;
					}
				}
				result.isGuess = true;
			}
		}
		position = exit;
	}

	if (position < ray.end)
	{
		result.end = SCREEN_RAY_OUT_OF_STEPS;
	}
	else if (!ray.endsAtFarPlane)
	{
		result.end = SCREEN_RAY_LEFT_SCREEN;
	}
	else
	{
		result.end = loadViewDistance(g_pixelSurfaces, (int2)floor(ray.start.xy + ray.end * ray.direction.xy)) == 0.f ? SCREEN_RAY_SKY : SCREEN_RAY_BEHIND;
	}
	return result;
}

#endif
