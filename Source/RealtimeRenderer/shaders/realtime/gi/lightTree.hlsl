#ifndef GI_LIGHT_TREE_HLSL_INCL
#define GI_LIGHT_TREE_HLSL_INCL

#include "realtime/gi/giTracing.hlsl"

//Keep in sync with RealtimeLightTree. A node with n lights is followed by all nodes of its first child, which has (n + 1) / 2 of the lights,
//and then by those of the second one. The lights of a node are next to each other
struct LightTreeNode
{
	float3 boundsMin; //of the centers of the lights
	float power;
	float3 boundsMax;
	float limit; //the largest range, in the tree of emitters the smallest radius
};

StructuredBuffer<LightTreeNode> g_giLightNodes : register(t81, space0);
//the indices of point and spot lights in the order of their tree, those of directional lights, the instance indices of emitters in the order of their tree
StructuredBuffer<uint> g_giLightIndices : register(t82, space0);

struct LightTree
{
	uint firstNode;
	uint firstLight; //in g_giLightIndices
	uint lightCount;
	float emitterLimit; //see isSampledEmitter, 0 for the tree of point and spot lights
};

LightTree getPunctualLightTree()
{
	LightTree tree;
	tree.firstNode = 0;
	tree.firstLight = 0;
	tree.lightCount = g_gi.punctualLightCount;
	tree.emitterLimit = 0.f;
	return tree;
}

LightTree getEmitterTree(float emitterLimit)
{
	LightTree tree;
	tree.firstNode = g_gi.punctualLightCount > 0 ? 2 * g_gi.punctualLightCount - 1 : 0;
	tree.firstLight = g_gi.punctualLightCount + g_gi.directionalLightCount;
	tree.lightCount = g_gi.emitterCount;
	tree.emitterLimit = emitterLimit;
	return tree;
}

//0 only if none of the lights below the node can be picked at this point
float calculateLightNodeWeight(LightTreeNode node, float3 positionWS, float emitterLimit)
{
	float3 halfSize = 0.5f * (node.boundsMax - node.boundsMin);
	float3 toCenter = abs(0.5f * (node.boundsMax + node.boundsMin) - positionWS);
	if (emitterLimit > 0.f)
	{
		//a bit more than needed, the exact rule is isSampledEmitter
		if (node.limit > emitterLimit * length(toCenter + halfSize) * 1.001f)
		{
			return 0.f;
		}
	}
	else
	{
		float3 toBounds = max(toCenter - halfSize, 0.f);
		if (dot(toBounds, toBounds) >= node.limit * node.limit)
		{
			return 0.f;
		}
	}
	//without a limit, a node would get nearly every pick next to its center, even if none of its lights is there
	return node.power / max(max(dot(toCenter, toCenter), 0.1f * dot(halfSize, halfSize)), 1e-8f);
}

struct LightTreePick
{
	uint light; //index in g_giLightIndices
	float probability; //0: there is no light for this point
};

LightTreePick pickFromLightTree(LightTree tree, float3 positionWS, inout GIRandom random)
{
	LightTreePick pick;
	pick.light = tree.firstLight;
	pick.probability = tree.lightCount > 0 ? 1.f : 0.f;
	uint node = tree.firstNode;
	uint lightCount = tree.lightCount;
	while (lightCount > 1)
	{
		uint firstCount = (lightCount + 1) / 2;
		uint secondNode = node + 2 * firstCount;
		float firstWeight = calculateLightNodeWeight(g_giLightNodes[node + 1], positionWS, tree.emitterLimit);
		float secondWeight = calculateLightNodeWeight(g_giLightNodes[secondNode], positionWS, tree.emitterLimit);
		float weightSum = firstWeight + secondWeight;
		if (weightSum <= 0.f)
		{
			pick.probability = 0.f;
			return pick;
		}
		if (random.next() * weightSum < firstWeight)
		{
			node += 1;
			lightCount = firstCount;
			pick.probability *= firstWeight / weightSum;
		}
		else
		{
			node = secondNode;
			pick.light += firstCount;
			lightCount -= firstCount;
			pick.probability *= secondWeight / weightSum;
		}
	}
	return pick;
}

#endif
