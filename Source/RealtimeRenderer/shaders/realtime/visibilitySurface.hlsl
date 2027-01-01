#ifndef REALTIME_VISIBILITY_SURFACE_HLSL_INCL
#define REALTIME_VISIBILITY_SURFACE_HLSL_INCL

#include "realtimeCommon.hlsl"
#include "sharedIncludes/depthConventions.h"

//the triangle at a pixel of the visibility target
struct VisibilitySurface
{
	float3 positionWS;
	float3 normalWS; //the triangle's, on the camera's side
	float3 normalOS; //the triangle's, on the side its winding gives
	float3 barycentrics;
	uint3 indices;
};

//only for pixels that show an instance (visibility.x is not 0)
uint getVisibilityInstanceIndex(uint4 visibility)
{
	return (visibility.x & ~REALTIME_CULL_PHASE2_BIT) - 1;
}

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

//meshEntry, transform: of the pixel's instance. viewDir: viewRayDirection of the pixel
VisibilitySurface fetchVisibilitySurface(uint4 visibility, MeshEntryGPU meshEntry, RenderObjectTransformDataGPU transform, float3 viewDir)
{
	float3x4 objToWorld = transform.getObjToWorld();

	VisibilitySurface surface;
	surface.indices = fetchIndices(meshEntry.indexBuffer, visibility.y);
	float3 p0;
	float3 p1;
	float3 p2;
	fetchMeshPositions(meshEntry.positionBuffer, surface.indices, p0, p1, p2);
	surface.normalOS = normalize(cross(p1 - p0, p2 - p0));
	p0 = mul(objToWorld, float4(p0, 1.f));
	p1 = mul(objToWorld, float4(p1, 1.f));
	p2 = mul(objToWorld, float4(p2, 1.f));

	float t;
	float3 cameraPos = g_realtimeView.cameraPositionWS.xyz;
	//the rasterizer found the pixel center inside the triangle, a grazing ray falls back to its centroid
	surface.positionWS = intersectTrianglePlane(cameraPos, viewDir, p0, p1, p2, t, surface.barycentrics) ? cameraPos + viewDir * t : (p0 + p1 + p2) / 3.f;

	surface.normalWS = normalize(cross(p1 - p0, p2 - p0));
	if (dot(surface.normalWS, viewDir) > 0.f)
	{
		surface.normalWS = -surface.normalWS;
	}
	return surface;
}

//interpolated from the vertices, in world space on the camera's side of the triangle
float3 fetchVisibilityNormal(VisibilitySurface surface, MeshEntryGPU meshEntry, RenderObjectTransformDataGPU transform)
{
	float3 normalOS = isValidPackedBufferInfo(meshEntry.normalBuffer) ? fetchMeshNormal(meshEntry.normalBuffer, surface.indices, surface.barycentrics) : surface.normalOS;
	float3 normalWS = normalize(mul(normalOS, (float3x3)transform.getWorldToObj()));
	return dot(normalWS, surface.normalWS) < 0.f ? -normalWS : normalWS;
}

#endif
