#include "realtimeCommon.hlsl"
#include "reprojection.hlsl"
#include "reprojectionCheck.hlsl"
#include "realtime/reflections/reflectionCommon.hlsl"
#include "common/commonMath.hlsl"
#include "sharedIncludes/depthConventions.h"

//keep in sync with VisibilityDebugResolveStage::PushConstants
struct ResolvePushConstants
{
	uint debugView; //Realtime.DebugView option
	uint pyramidMip; //_DEBUG.Culling.PyramidMip
	uint visibilityHistoryIsValid; //RealtimeMotionStage::isVisibilityHistoryValid
};
PUSH_CONSTANTS_DECLARE(ResolvePushConstants, g_resolve);

Texture2D<float4> g_litColor : register(t1, space0); //tonemapped
Texture2D<float4> g_litColorHdr : register(t26, space0); //before tonemapping, the LightCount, FroxelLights and shadow views
Texture2D<uint4> g_visibility : register(t2, space0);
Texture2D<float> g_depth : register(t10, space0);
Texture2D<float> g_depthPyramid : register(t11, space0); //farthest (reversed-Z) depth, mip 0 the largest power of two at most the render resolution
Texture2D<float4> g_displacement : register(t67, space0);
Texture2D<uint2> g_previousSurfaces : register(t68, space0);
Texture2D<uint4> g_previousVisibility : register(t69, space0);
Texture2D<float4> g_giDebugColor : register(t80, space0); //a single pixel in all other views
//a single pixel while nothing is traced
Texture2D<float4> g_reflection : register(t112, space0);
Texture2D<float4> g_reflectionRayLight : register(t116, space0);

struct Input
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD0;
};

float3 hashToColor(uint h)
{
	return float3(h & 0xFF, (h >> 8) & 0xFF, (h >> 16) & 0xFF) / 255.f;
}

//log scale: white at the near plane, black at the far plane
float4 depthToDebugColor(float depth)
{
	if (depth <= DEPTH_FAR)
	{
		return float4(0.05f, 0.05f, 0.1f, 1.f);
	}
	float2 nearFar = g_realtimeView.nearFar.xy;
	float distance = depthToViewDistance(depth, nearFar);
	float t = saturate(log(distance / nearFar.x) / log(nearFar.y / nearFar.x));
	return float4((1.f - t).xxx, 1.f);
}

//black only if it is exactly 0. Otherwise the hue is the direction and the brightness the length, from 0.15 at 0.01 pixels to 1 at 100 pixels
float3 motionToColor(float2 motion)
{
	if (all(motion == 0.f))
	{
		return 0.f;
	}
	float hue = atan2(motion.y, motion.x) / (2.f * PI) + 0.5f;
	float brightness = lerp(0.15f, 1.f, saturate(log10(length(motion)) * 0.25f + 0.5f));
	return saturate(abs(frac(hue + float3(0.f, 2.f, 1.f) / 3.f) * 6.f - 3.f) - 1.f) * brightness;
}

float4 main(Input input) : SV_TARGET
{
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_LIT || g_resolve.debugView == REALTIME_DEBUG_VIEW_DIFFUSE_LIGHTING || g_resolve.debugView == REALTIME_DEBUG_VIEW_SPECULAR)
	{
		return g_litColor.Load(int3(input.pos.xy, 0));
	}
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_LIGHT_COUNT || g_resolve.debugView == REALTIME_DEBUG_VIEW_FROXEL_LIGHTS || g_resolve.debugView == REALTIME_DEBUG_VIEW_SHADOW_TILES || g_resolve.debugView == REALTIME_DEBUG_VIEW_SHADOW_ATLAS || g_resolve.debugView == REALTIME_DEBUG_VIEW_SHADOW_FACTOR)
	{
		return g_litColorHdr.Load(int3(input.pos.xy, 0));
	}
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_GI_INDIRECT || g_resolve.debugView == REALTIME_DEBUG_VIEW_GI_CELLS || g_resolve.debugView == REALTIME_DEBUG_VIEW_GI_PROBES || g_resolve.debugView == REALTIME_DEBUG_VIEW_GI_UPDATES)
	{
		return g_giDebugColor.Load(int3(input.pos.xy, 0));
	}
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_REFLECTIONS)
	{
		//the alpha is for tests, nobody sees it
		float4 light = g_reflection.Load(int3(input.pos.xy, 0));
		return light / (1.f + light);
	}
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_REFLECTION_RAYS)
	{
		//every pixel shows the ray of its block
		uint2 blocks;
		g_reflectionRayLight.GetDimensions(blocks.x, blocks.y);
		uint2 raySpacing = min(((uint2)g_realtimeView.renderResolution.xy + blocks - 1) / blocks, 2);
		return float4(getReflectionSourceColor(g_reflectionRayLight.Load(int3((uint2)input.pos.xy / raySpacing, 0)).a), 1.f);
	}
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_DEPTH)
	{
		return depthToDebugColor(g_depth.Load(int3(input.pos.xy, 0)));
	}
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_DEPTH_PYRAMID)
	{
		uint width, height, mipCount;
		g_depthPyramid.GetDimensions(0, width, height, mipCount);
		uint mip = min(g_resolve.pyramidMip, mipCount - 1);
		uint2 mipSize = max(uint2(width, height) >> mip, uint2(1, 1));
		uint2 coord = min(uint2(input.pos.xy * g_realtimeView.renderResolution.zw * float2(mipSize)), mipSize - 1);
		return depthToDebugColor(g_depthPyramid.Load(int3(coord, mip)));
	}

	//since the previous frame. White without a previous position
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_MOTION)
	{
		float4 displacement = loadDisplacement(g_displacement, (int2)input.pos.xy);
		Reprojection previous = reprojectPixel(input.pos.xy, g_depth.Load(int3(input.pos.xy, 0)), displacement);
		bool hasPrevious = historyIsValid() && displacement.w == 0.f && previous.viewDistance >= 0.f;
		return float4(hasPrevious ? motionToColor(input.pos.xy - previous.pixel) : 1.f, 1.f);
	}

	uint4 visibility = g_visibility.Load(int3(input.pos.xy, 0));
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_REPROJECTION)
	{
		float depth = g_depth.Load(int3(input.pos.xy, 0));
		float4 displacement = loadDisplacement(g_displacement, (int2)input.pos.xy);
		return float4(checkReprojection(input.pos.xy, depth, displacement, visibility, g_previousSurfaces, g_previousVisibility, g_resolve.visibilityHistoryIsValid != 0), 1.f);
	}
	if (visibility.x == 0)
	{
		return float4(0.05f, 0.05f, 0.05f, 1.f);
	}

	//phase 1 (visible against the previous frame's depth) in gray, phase 2 (found visible against phase 1's depth) in orange.
	//Only this view's shader variant marks the phase in the visibility target
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_CULL_PHASE)
	{
		bool drawnInPhase2 = (visibility.x & REALTIME_CULL_PHASE2_BIT) != 0;
		uint phaseInstanceIndex = getVisibilityInstanceIndex(visibility);
		float phaseShade = 0.85f + 0.15f * ((hash(visibility.y, phaseInstanceIndex) & 0xFF) / 255.f);
		float3 phaseColor = drawnInPhase2 ? float3(1.f, 0.45f, 0.1f) : float3(0.55f, 0.55f, 0.6f);
		return float4(phaseColor * phaseShade, 1.f);
	}

	uint instanceIndex = visibility.x - 1;

	//the material's scattering radius on screen, per color channel: 64 pixels and above are white
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_SUBSURFACE_RADIUS)
	{
		float4 radiusAmount = getMaterialEntry(getMaterialAndMeshIndicesForInstance(instanceIndex).x).subsurfaceRadiusAmount;
		float viewDistance = depthToViewDistance(g_depth.Load(int3(input.pos.xy, 0)), g_realtimeView.nearFar.xy);
		float3 radiusInPixels = radiusAmount.xyz * getPixelsPerUnit(viewDistance).y;
		return float4(radiusAmount.w > 0.f ? radiusInPixels / 64.f : 0.f, 1.f);
	}

	uint primitiveId = visibility.y;
	float2 uv = asfloat(visibility.zw);

	float3 instanceColor = hashToColor(hash(instanceIndex + 1)) * 0.8f + 0.2f;
	float primitiveShade = 0.85f + 0.15f * ((hash(primitiveId, instanceIndex) & 0xFF) / 255.f);

	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_MESHLETS)
	{
		uint2 matMeshIndices = getMaterialAndMeshIndicesForInstance(instanceIndex);
		MeshEntryGPU meshEntry = getMeshEntry(matMeshIndices.y);
		uint meshlet = findMeshletForPrimitive(meshEntry, primitiveId);
		float3 meshletColor = hashToColor(hash(meshlet + 1)) * 0.8f + 0.2f;
		return float4(meshletColor * primitiveShade, 1.f);
	}
	//one color per pose slot, darker when it was not skinned this frame, gray without a slot
	if (g_resolve.debugView == REALTIME_DEBUG_VIEW_POSE_SLOTS)
	{
		MeshEntryGPU meshEntry = getMeshEntry(getMaterialAndMeshIndicesForInstance(instanceIndex).y);
		if (meshEntry.poseSlot == 0)
		{
			return float4(0.5f * primitiveShade.xxx, 1.f);
		}
		float3 slotColor = hashToColor(hash(meshEntry.poseSlot)) * 0.8f + 0.2f;
		float skinnedShade = meshEntry.skinnedFrame == g_realtimeView.history.y ? 1.f : 0.35f;
		return float4(slotColor * skinnedShade * primitiveShade, 1.f);
	}
	float2 uvCell = floor(frac(uv) * 8.f);
	float checker = (uint(uvCell.x + uvCell.y) & 1) != 0 ? 1.f : 0.75f;

	return float4(instanceColor * primitiveShade * checker, 1.f);
}
