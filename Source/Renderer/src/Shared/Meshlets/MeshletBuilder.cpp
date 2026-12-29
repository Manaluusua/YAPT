#include <Renderer/Shared/Meshlets/MeshletBuilder.h>
#include <Renderer/Shared/RendererCache.h>
#include <Common/Logger.h>
#include <Math/AABB.h>
#include <meshletTypes.h>
#include <meshoptimizer.h>
#include <algorithm>
#include <cassert>
#include <array>
#include <cstring>
#include <limits>

namespace
{
	// Bump whenever the build steps, the flattening or the payload layout change.
	constexpr uint32_t MESHLET_BUILD_VERSION = 1;
	constexpr uint32_t MESHLET_PAYLOAD_MAGIC = 0x4C48534D; // 'MSHL'
	const char* const MESHLET_CACHE_CATEGORY = "meshlets";

	struct PayloadHeader
	{
		uint32_t magic;
		uint32_t buildVersion;
		uint64_t indexCount;
		uint32_t use16BitIndices;
		uint32_t vertexCount;
		uint64_t meshletCount;
		float boundsMin[3];
		float boundsMax[3];
	};

	uint32_t readIndex(const void* indices, bool use16Bit, size_t i)
	{
		return use16Bit ? uint32_t(static_cast<const uint16_t*>(indices)[i]) : static_cast<const uint32_t*>(indices)[i];
	}

	const float* positionAt(const YAPT::MeshletBuildInput& input, size_t vertex)
	{
		return reinterpret_cast<const float*>(static_cast<const uint8_t*>(input.positions) + vertex * input.positionStrideInBytes);
	}

	uint32_t findMaxIndex(const void* indices, bool use16Bit, size_t count)
	{
		uint32_t maxIndex = 0;
		for (size_t i = 0; i < count; ++i)
		{
			maxIndex = std::max(maxIndex, readIndex(indices, use16Bit, i));
		}
		return maxIndex;
	}

	size_t referencedVertexCount(const YAPT::MeshletBuildInput& input)
	{
		return input.indexCount == 0 ? 0 : size_t(findMaxIndex(input.indices, input.use16BitIndices, input.indexCount)) + 1;
	}

	void addPositions(YAPT::RendererCacheKeyBuilder& kb, const YAPT::MeshletBuildInput& input, size_t vertexCount)
	{
		constexpr size_t POSITION_SIZE = sizeof(float) * 3;
		if (input.positionStrideInBytes == POSITION_SIZE)
		{
			kb.addBytes(input.positions, vertexCount * POSITION_SIZE);
			return;
		}

		constexpr size_t CHUNK_VERTICES = 4096;
		std::array<float, CHUNK_VERTICES * 3> chunk;
		for (size_t start = 0; start < vertexCount; start += CHUNK_VERTICES)
		{
			const size_t count = std::min(CHUNK_VERTICES, vertexCount - start);
			for (size_t v = 0; v < count; ++v)
			{
				memcpy(&chunk[v * 3], positionAt(input, start + v), POSITION_SIZE);
			}
			kb.addBytes(chunk.data(), count * POSITION_SIZE);
		}
	}

	YAPT::RendererCacheKey computeKeyWithIndices(const YAPT::MeshletBuildInput& input, const void* indices)
	{
		const size_t indexSize = input.use16BitIndices ? 2 : 4;
		const size_t vertexCount = input.indexCount == 0 ? 0 : size_t(findMaxIndex(indices, input.use16BitIndices, input.indexCount)) + 1;

		YAPT::RendererCacheKeyBuilder kb;
		kb.addString(MESHLET_CACHE_CATEGORY)
			.addPod(MESHLET_BUILD_VERSION)
			.addPod(uint32_t(MESHOPTIMIZER_VERSION))
			.addPod(uint32_t(MESHLET_MAX_VERTICES))
			.addPod(uint32_t(MESHLET_MAX_TRIANGLES))
			.addPod(float(MESHLET_CONE_WEIGHT))
			.addPod(uint32_t(input.use16BitIndices ? 1 : 0))
			.addPod(uint64_t(input.indexCount))
			.addBytes(indices, input.indexCount * indexSize)
			.addPod(uint32_t(YAPT::ResourceFormat::RGB32_SFLOAT))
			.addPod(uint64_t(vertexCount));
		addPositions(kb, input, vertexCount);
		return kb.finalize();
	}

#ifndef NDEBUG
	bool sameTriangleSet(const YAPT::MeshletBuildInput& input, const YAPT::MeshletBuildData& data)
	{
		const size_t triangleCount = input.indexCount / 3;
		auto collect = [triangleCount, &input](const void* indices)
		{
			YAPT::Vector<std::array<uint32_t, 3>> tris(triangleCount);
			for (size_t t = 0; t < triangleCount; ++t)
			{
				std::array<uint32_t, 3> tri = { readIndex(indices, input.use16BitIndices, t * 3), readIndex(indices, input.use16BitIndices, t * 3 + 1), readIndex(indices, input.use16BitIndices, t * 3 + 2) };
				// rotate so the smallest index is first, keeps winding
				const size_t first = size_t(std::min_element(tri.begin(), tri.end()) - tri.begin());
				std::rotate(tri.begin(), tri.begin() + first, tri.end());
				tris[t] = tri;
			}
			std::sort(tris.begin(), tris.end());
			return tris;
		};
		const auto before = collect(input.indices);
		const auto after = collect(data.indices.data());
		return std::equal(before.begin(), before.end(), after.begin(), after.end());
	}

	bool meshletBoundsContainVertices(const YAPT::MeshletBuildInput& input, const YAPT::MeshletBuildData& data)
	{
		for (const YAPT::MeshletDefinition& m : data.meshlets)
		{
			for (uint32_t i = m.firstIndex; i < m.firstIndex + m.triangleCount * 3; ++i)
			{
				const float* p = positionAt(input, readIndex(data.indices.data(), data.use16BitIndices, i));
				for (int c = 0; c < 3; ++c)
				{
					if (p[c] < m.boundsMin[c] || p[c] > m.boundsMax[c])
					{
						return false;
					}
				}
			}
		}
		return true;
	}
#endif
}

namespace YAPT
{
	bool MeshletBuilder::validateInput(const MeshletBuildInput& input)
	{
		if (input.indexCount % 3 != 0)
		{
			YAPT_LOG_ERROR("Meshlet build: index count %zu is not a multiple of 3", input.indexCount);
			return false;
		}
		if (input.indexCount > 0 && (!input.indices || !input.positions))
		{
			YAPT_LOG_ERROR("Meshlet build: missing index or position data");
			return false;
		}
		if (input.positionFormat != ResourceFormat::RGB32_SFLOAT && input.positionFormat != ResourceFormat::RGBA32_SFLOAT)
		{
			YAPT_LOG_ERROR("Meshlet build: unsupported position format");
			return false;
		}
		const size_t minStride = input.positionFormat == ResourceFormat::RGBA32_SFLOAT ? 16 : 12;
		if (input.positionStrideInBytes < minStride || input.positionStrideInBytes > 256 || input.positionStrideInBytes % 4 != 0)
		{
			YAPT_LOG_ERROR("Meshlet build: unsupported position stride %zu", input.positionStrideInBytes);
			return false;
		}
		if (referencedVertexCount(input) > input.vertexCount)
		{
			YAPT_LOG_ERROR("Meshlet build: indices reference vertices beyond the vertex count %zu", input.vertexCount);
			return false;
		}
		return true;
	}

	RendererCacheKey MeshletBuilder::computeKey(const MeshletBuildInput& input)
	{
		return computeKeyWithIndices(input, input.indices);
	}

	void MeshletBuilder::computeBounds(const MeshletBuildInput& input, vec3p& boundsMin, vec3p& boundsMax)
	{
		AABB bounds = AABB::createEmpty();
		if (input.indices && input.positions)
		{
			for (size_t i = 0; i < input.indexCount; ++i)
			{
				const uint32_t index = readIndex(input.indices, input.use16BitIndices, i);
				if (index < input.vertexCount)
				{
					const float* p = positionAt(input, index);
					bounds.encapsulate(vec3(p[0], p[1], p[2]));
				}
			}
		}
		if (bounds.isEmpty())
		{
			bounds = AABB(vec3(0.f), vec3(0.f));
		}
		boundsMin = vec3p(bounds.min);
		boundsMax = vec3p(bounds.max);
	}

	bool MeshletBuilder::meshletsTileRange(const MeshletDefinition* meshlets, size_t meshletCount, size_t indexCount)
	{
		size_t next = 0;
		for (size_t i = 0; i < meshletCount; ++i)
		{
			if (meshlets[i].firstIndex != next)
			{
				return false;
			}
			next += size_t(meshlets[i].triangleCount) * 3;
		}
		return next == indexCount;
	}

	bool MeshletBuilder::build(const MeshletBuildInput& input, MeshletBuildData& out)
	{
		if (!validateInput(input))
		{
			return false;
		}

		const size_t indexSize = input.use16BitIndices ? 2 : 4;
		out.indexCount = input.indexCount;
		out.use16BitIndices = input.use16BitIndices;
		out.indices.resize(input.indexCount * indexSize);
		out.meshlets.clear();
		out.boundsMin = vec3p(0.f);
		out.boundsMax = vec3p(0.f);

		if (input.indexCount == 0)
		{
			return true;
		}

		const size_t vertexCount = referencedVertexCount(input);

		Vector<uint32_t> indices32(input.indexCount);
		for (size_t i = 0; i < input.indexCount; ++i)
		{
			indices32[i] = readIndex(input.indices, input.use16BitIndices, i);
		}

		const size_t maxMeshlets = meshopt_buildMeshletsBound(input.indexCount, MESHLET_MAX_VERTICES, MESHLET_MAX_TRIANGLES);
		Vector<meshopt_Meshlet> meshlets(maxMeshlets);
		Vector<unsigned int> meshletVertices(input.indexCount);
		Vector<unsigned char> meshletTriangles(input.indexCount);

		const float* positions = static_cast<const float*>(input.positions);
		const size_t meshletCount = meshopt_buildMeshlets(meshlets.data(), meshletVertices.data(), meshletTriangles.data(),
			indices32.data(), input.indexCount, positions, vertexCount, input.positionStrideInBytes,
			MESHLET_MAX_VERTICES, MESHLET_MAX_TRIANGLES, MESHLET_CONE_WEIGHT);

		out.meshlets.resize(meshletCount);

		AABB total = AABB::createEmpty();
		size_t writeIndex = 0;
		for (size_t m = 0; m < meshletCount; ++m)
		{
			const meshopt_Meshlet& src = meshlets[m];
			unsigned int* verts = &meshletVertices[src.vertex_offset];
			unsigned char* tris = &meshletTriangles[src.triangle_offset];

			meshopt_optimizeMeshlet(verts, tris, src.triangle_count, src.vertex_count);
			const meshopt_Bounds bounds = meshopt_computeMeshletBounds(verts, tris, src.triangle_count, positions, vertexCount, input.positionStrideInBytes);

			MeshletDefinition& dst = out.meshlets[m];
			dst.firstIndex = uint32_t(writeIndex);
			dst.triangleCount = src.triangle_count;
			dst.sphereCenter = vec3p(bounds.center[0], bounds.center[1], bounds.center[2]);
			dst.sphereRadius = bounds.radius;
			dst.coneAxis = vec3p(bounds.cone_axis[0], bounds.cone_axis[1], bounds.cone_axis[2]);
			dst.coneCutoff = bounds.cone_cutoff;

			AABB meshletBounds = AABB::createEmpty();
			for (unsigned int v = 0; v < src.vertex_count; ++v)
			{
				const float* p = positionAt(input, verts[v]);
				meshletBounds.encapsulate(vec3(p[0], p[1], p[2]));
			}
			dst.boundsMin = vec3p(meshletBounds.min);
			dst.boundsMax = vec3p(meshletBounds.max);
			total.encapsulate(meshletBounds);

			for (size_t i = 0; i < size_t(src.triangle_count) * 3; ++i)
			{
				const uint32_t index = verts[tris[i]];
				if (input.use16BitIndices)
				{
					reinterpret_cast<uint16_t*>(out.indices.data())[writeIndex] = uint16_t(index);
				}
				else
				{
					reinterpret_cast<uint32_t*>(out.indices.data())[writeIndex] = index;
				}
				++writeIndex;
			}
		}

		if (writeIndex != input.indexCount)
		{
			YAPT_LOG_ERROR("Meshlet build: meshlets cover %zu of %zu indices", writeIndex, input.indexCount);
			return false;
		}

		out.boundsMin = vec3p(total.min);
		out.boundsMax = vec3p(total.max);

		assert(meshletsTileRange(out.meshlets.data(), out.meshlets.size(), out.indexCount));
		assert(sameTriangleSet(input, out));
		assert(meshletBoundsContainVertices(input, out));
		return true;
	}

	void MeshletBuilder::serialize(const MeshletBuildData& data, uint32_t vertexCount, Vector<uint8_t>& out)
	{
		PayloadHeader header = {};
		header.magic = MESHLET_PAYLOAD_MAGIC;
		header.buildVersion = MESHLET_BUILD_VERSION;
		header.indexCount = data.indexCount;
		header.use16BitIndices = data.use16BitIndices ? 1 : 0;
		header.vertexCount = vertexCount;
		header.meshletCount = data.meshlets.size();
		memcpy(header.boundsMin, &data.boundsMin, sizeof(header.boundsMin));
		memcpy(header.boundsMax, &data.boundsMax, sizeof(header.boundsMax));

		const size_t meshletBytes = data.meshlets.size() * sizeof(MeshletDefinition);
		out.resize(sizeof(header) + data.indices.size() + meshletBytes);
		memcpy(out.data(), &header, sizeof(header));
		if (!data.indices.empty())
		{
			memcpy(out.data() + sizeof(header), data.indices.data(), data.indices.size());
		}
		if (meshletBytes > 0)
		{
			memcpy(out.data() + sizeof(header) + data.indices.size(), data.meshlets.data(), meshletBytes);
		}
	}

	bool MeshletBuilder::deserialize(const uint8_t* data, size_t size, const MeshletBuildInput& source, MeshletBuildData& out)
	{
		if (size < sizeof(PayloadHeader))
		{
			return false;
		}
		PayloadHeader header;
		memcpy(&header, data, sizeof(header));

		const size_t indexSize = source.use16BitIndices ? 2 : 4;
		const size_t indexBytes = source.indexCount * indexSize;
		const uint64_t vertexCount = referencedVertexCount(source);

		if (header.magic != MESHLET_PAYLOAD_MAGIC || header.buildVersion != MESHLET_BUILD_VERSION
			|| header.indexCount != source.indexCount || header.use16BitIndices != (source.use16BitIndices ? 1u : 0u)
			|| header.vertexCount != vertexCount
			|| header.meshletCount > source.indexCount / 3 + 1
			|| size != sizeof(header) + indexBytes + header.meshletCount * sizeof(MeshletDefinition))
		{
			return false;
		}

		out.indexCount = source.indexCount;
		out.use16BitIndices = source.use16BitIndices;
		out.indices.assign(data + sizeof(header), data + sizeof(header) + indexBytes);
		out.meshlets.resize(size_t(header.meshletCount));
		if (header.meshletCount > 0)
		{
			memcpy(out.meshlets.data(), data + sizeof(header) + indexBytes, size_t(header.meshletCount) * sizeof(MeshletDefinition));
		}
		memcpy(&out.boundsMin, header.boundsMin, sizeof(header.boundsMin));
		memcpy(&out.boundsMax, header.boundsMax, sizeof(header.boundsMax));

		if (!meshletsTileRange(out.meshlets.data(), out.meshlets.size(), out.indexCount))
		{
			return false;
		}
		if (out.indexCount > 0 && findMaxIndex(out.indices.data(), out.use16BitIndices, out.indexCount) + 1 != vertexCount)
		{
			return false;
		}

		assert(sameTriangleSet(source, out));
		return true;
	}

	bool MeshletBuilder::buildCached(RendererCache& cache, const MeshletBuildInput& input, MeshletBuildData& out)
	{
		if (!validateInput(input))
		{
			return false;
		}
		return buildCached(cache, input, computeKey(input), out);
	}

	bool MeshletBuilder::buildCached(RendererCache& cache, const MeshletBuildInput& input, const RendererCacheKey& key, MeshletBuildData& out)
	{

		Vector<uint8_t> payload;
		if (cache.loadBlob(MESHLET_CACHE_CATEGORY, key, payload))
		{
			if (deserialize(payload.data(), payload.size(), input, out))
			{
				return true;
			}
			YAPT_LOG_WARNING("Meshlet cache entry failed validation, rebuilding");
		}

		if (!build(input, out))
		{
			return false;
		}

		if (cache.isEnabled())
		{
			serialize(out, uint32_t(referencedVertexCount(input)), payload);
			cache.storeBlob(MESHLET_CACHE_CATEGORY, key, payload.data(), payload.size());

			const RendererCacheKey outputKey = computeKeyWithIndices(input, out.indices.data());
			if (outputKey != key)
			{
				cache.storeBlob(MESHLET_CACHE_CATEGORY, outputKey, payload.data(), payload.size());
			}
		}
		return true;
	}
}
