#ifndef GI_PROBE_PLACEMENT_HLSL_INCL
#define GI_PROBE_PLACEMENT_HLSL_INCL

#include "realtime/gi/screenProbes.hlsl"
#include "realtime/visibilitySurface.hlsl"
#include "common/rayHits.hlsl"

Texture2D<uint4> g_visibility : register(t2, space0);

//a new probe on the surface that a pixel shows. Only for pixels that show an instance
ScreenProbe placeProbe(uint2 pixel)
{
	uint4 visibility = g_visibility.Load(int3(pixel, 0));
	uint instanceIndex = getVisibilityInstanceIndex(visibility);
	MeshEntryGPU meshEntry = getMeshEntry(getMaterialAndMeshIndicesForInstance(instanceIndex).y);
	RenderObjectTransformDataGPU transform = getTransformDataForInstance(instanceIndex);
	VisibilitySurface surface = fetchVisibilitySurface(visibility, meshEntry, transform, viewRayDirection(pixel + 0.5f));

	ScreenProbe probe;
	probe.positionWS = calculateHitPositionWS(instanceIndex, visibility.y, surface.barycentrics.yz);
	probe.normal = packNormal(fetchVisibilityNormal(surface, meshEntry, transform));
	probe.triangleNormal = packNormal(surface.normalWS);
	probe.pixel = pixel.x | (pixel.y << 16);
	probe.updates = 0;
	probe.variance = 0.f;
	return probe;
}

#endif
