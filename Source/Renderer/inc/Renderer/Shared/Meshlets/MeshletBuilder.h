#pragma once

#include <Renderer/Meshlet.h>
#include <Renderer/RendererCacheProvider.h>
#include <vector>
#include <stdint.h>

namespace YAPT
{
	class RendererCache;

	struct MeshletBuildData
	{
		std::vector<uint8_t> indices; // reordered, same format as the input
		std::vector<MeshletDefinition> meshlets;
		vec3p boundsMin = vec3p(0.f);
		vec3p boundsMax = vec3p(0.f);
		size_t indexCount = 0;
		bool use16BitIndices = false;
	};

	class MeshletBuilder
	{
	public:
		static bool validateInput(const MeshletBuildInput& input);

		// Covers every byte the result depends on: build settings, library version, indices and referenced positions.
		static RendererCacheKey computeKey(const MeshletBuildInput& input);

		static bool build(const MeshletBuildInput& input, MeshletBuildData& out);

		// Loads from the cache, or builds and stores the result under both the source key and the key of the reordered output.
		static bool buildCached(RendererCache& cache, const MeshletBuildInput& input, MeshletBuildData& out);
		static bool buildCached(RendererCache& cache, const MeshletBuildInput& input, const RendererCacheKey& key, MeshletBuildData& out);

		static void serialize(const MeshletBuildData& data, uint32_t vertexCount, std::vector<uint8_t>& out);
		static bool deserialize(const uint8_t* data, size_t size, const MeshletBuildInput& source, MeshletBuildData& out);

		// Bounds of the referenced vertices, used when no meshlets could be built.
		static void computeBounds(const MeshletBuildInput& input, vec3p& boundsMin, vec3p& boundsMax);

		// Meshlets must tile [0, indexCount) in order with whole triangles.
		static bool meshletsTileRange(const MeshletDefinition* meshlets, size_t meshletCount, size_t indexCount);
	};
}
