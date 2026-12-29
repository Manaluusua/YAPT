#include <Renderer/VertexGeneration.h>
#include <Common/JobSystem.h>
#include <Common/Logger.h>
#include <Common/Profiler.h>
#include <meshoptimizer.h>
#include <algorithm>
#include <cassert>
#include <cstring>
#include <thread>

namespace YAPT
{
	namespace
	{
		constexpr size_t CORNERS_PER_NORMAL_JOB = 3 * 32768;
		constexpr size_t MIN_CORNERS_FOR_THREADS = 30000;
		constexpr size_t MAX_THREADS = 16;
		constexpr uint32_t NO_VERTEX = uint32_t(-1);

		struct Primitive
		{
			const VertexGenerationInput* input = nullptr;
			GeneratedVertices* result = nullptr;
			size_t cornerCount = 0;
			//only for flat normals with tangents
			Vector<vec3p> cornerPositions;
			Vector<vec2p> cornerUVs;
		};

		struct NormalJob
		{
			Primitive* primitive;
			size_t firstCorner;
			size_t endCorner;
		};

		template<typename T>
		T readVertex(const void* data, size_t stride, uint32_t vertex)
		{
			T value;
			memcpy(&value, static_cast<const uint8_t*>(data) + vertex * stride, sizeof(T));
			return value;
		}

		uint32_t getSourceVertex(const VertexGenerationInput& input, size_t corner)
		{
			return input.indices != nullptr ? input.indices[corner] : uint32_t(corner);
		}

		vec3p calculateFlatNormal(const vec3p& a, const vec3p& b, const vec3p& c)
		{
			//doubles, because the products of tiny edges are too small for floats
			const glm::dvec3 normal = glm::cross(glm::dvec3(b) - glm::dvec3(a), glm::dvec3(c) - glm::dvec3(a));
			const double length = glm::length(normal);
			return length > 0.0 ? vec3p(normal / length) : vec3p(0.f, 1.f, 0.f);
		}

		void generateFlatNormals(void* userData)
		{
			YAPT_PROFILE_SCOPE("Generate flat normals");
			const NormalJob& job = *static_cast<NormalJob*>(userData);
			Primitive& primitive = *job.primitive;
			const VertexGenerationInput& input = *primitive.input;
			GeneratedVertices& result = *primitive.result;

			for (size_t first = job.firstCorner; first < job.endCorner; first += 3)
			{
				vec3p positions[3];
				for (size_t i = 0; i < 3; ++i)
				{
					const uint32_t source = getSourceVertex(input, first + i);
					positions[i] = readVertex<vec3p>(input.positions, input.positionStrideInBytes, source);
					result.sourceVertices[first + i] = source;
					result.indices[first + i] = uint32_t(first + i);
					if (input.uvs != nullptr)
					{
						primitive.cornerPositions[first + i] = positions[i];
						primitive.cornerUVs[first + i] = readVertex<vec2p>(input.uvs, input.uvStrideInBytes, source);
					}
				}
				const vec3p normal = calculateFlatNormal(positions[0], positions[1], positions[2]);
				std::fill_n(&result.normals[first], 3, normal);
			}
		}

		//for triangles without an area in uv space
		vec3 getTangentWithoutUVs(const vec3& normal)
		{
			//two directions that are perpendicular to each other and not close to an axis, like most normals of boxes
			for (const vec3& direction : { vec3(0.36f, 0.48f, 0.8f), vec3(0.8f, -0.6f, 0.f) })
			{
				const vec3 tangent = direction - normal * glm::dot(direction, normal);
				const float length = glm::length(tangent);
				if (length > 0.1f)
				{
					return tangent / length;
				}
			}
			return vec3(0.36f, 0.48f, 0.8f);
		}

		void finishTangents(Vector<vec4p>& tangents, const VertexGenerationInput& input, const Vector<vec3p>& cornerNormals)
		{
			for (size_t corner = 0; corner < tangents.size(); ++corner)
			{
				vec4p& tangent = tangents[corner];
				const vec3 direction(tangent);
				if (glm::dot(direction, direction) < 0.5f)
				{
					const vec3 normal(cornerNormals.empty() ? readVertex<vec3p>(input.normals, input.normalStrideInBytes, getSourceVertex(input, corner)) : cornerNormals[corner]);
					tangent = vec4p(getTangentWithoutUVs(normal), tangent.w);
				}
				//meshoptimizer's bitangent points along +v
				tangent.w = -tangent.w;
			}
		}

		void splitVertices(const VertexGenerationInput& input, const Vector<vec4p>& cornerTangents, GeneratedVertices& result)
		{
			//the vertices made from the same source are a linked list
			Vector<uint32_t> firstVertices(input.vertexCount, NO_VERTEX);
			Vector<uint32_t> nextVertices;
			const size_t expectedCount = std::min(input.vertexCount, cornerTangents.size());
			nextVertices.reserve(expectedCount);
			result.sourceVertices.reserve(expectedCount);
			result.tangents.reserve(expectedCount);

			result.indices.resize(cornerTangents.size());
			for (size_t corner = 0; corner < cornerTangents.size(); ++corner)
			{
				const uint32_t source = getSourceVertex(input, corner);
				const vec4p& tangent = cornerTangents[corner];
				uint32_t vertex = firstVertices[source];
				while (vertex != NO_VERTEX && result.tangents[vertex] != tangent)
				{
					vertex = nextVertices[vertex];
				}
				if (vertex == NO_VERTEX)
				{
					vertex = uint32_t(result.tangents.size());
					nextVertices.push_back(firstVertices[source]);
					firstVertices[source] = vertex;
					result.sourceVertices.push_back(source);
					result.tangents.push_back(tangent);
				}
				result.indices[corner] = vertex;
			}
		}

		void generateTangents(void* userData)
		{
			YAPT_PROFILE_SCOPE("Generate tangents");
			Primitive& primitive = *static_cast<Primitive*>(userData);
			const VertexGenerationInput& input = *primitive.input;
			GeneratedVertices& result = *primitive.result;
			//zero tangents where the uvs give no direction, finishTangents replaces them
			constexpr unsigned int OPTIONS = meshopt_TangentCompatible | meshopt_TangentZeroFallback;

			if (input.normals == nullptr)
			{
				result.tangents.resize(primitive.cornerCount);
				meshopt_generateTangents(&result.tangents[0].x, nullptr, primitive.cornerCount, &primitive.cornerPositions[0].x, primitive.cornerCount, sizeof(vec3p),
					&result.normals[0].x, sizeof(vec3p), &primitive.cornerUVs[0].x, sizeof(vec2p), OPTIONS);
				finishTangents(result.tangents, input, result.normals);
				return;
			}

			Vector<vec4p> cornerTangents(primitive.cornerCount);
			meshopt_generateTangents(&cornerTangents[0].x, input.indices, primitive.cornerCount, static_cast<const float*>(input.positions),
				input.indices != nullptr ? input.vertexCount : primitive.cornerCount, input.positionStrideInBytes,
				static_cast<const float*>(input.normals), input.normalStrideInBytes, static_cast<const float*>(input.uvs), input.uvStrideInBytes, OPTIONS);
			finishTangents(cornerTangents, input, result.normals);
			splitVertices(input, cornerTangents, result);
		}

		bool areIndicesValid(const VertexGenerationInput& input)
		{
			if (input.indices == nullptr || input.indexCount == 0)
			{
				return true;
			}
			const uint32_t maxIndex = *std::max_element(input.indices, input.indices + input.indexCount);
			if (maxIndex >= input.vertexCount)
			{
				YAPT_LOG_ERROR("Generating normals and tangents: there is an index %u, but only %zu vertices", maxIndex, input.vertexCount);
				return false;
			}
			return true;
		}
	}

	bool generateVertexAttributes(const VertexGenerationInput* inputs, GeneratedVertices* results, size_t count, size_t threadCount)
	{
		YAPT_PROFILE_FUNCTION();

		Vector<Primitive> primitives;
		primitives.reserve(count);
		size_t totalCornerCount = 0;
		size_t normalJobCount = 0;
		for (size_t i = 0; i < count; ++i)
		{
			const VertexGenerationInput& input = inputs[i];
			assert(input.normals == nullptr || input.uvs != nullptr);
			if (!areIndicesValid(input))
			{
				return false;
			}

			results[i] = GeneratedVertices();
			const size_t cornerCount = (input.indices != nullptr ? input.indexCount : input.vertexCount) / 3 * 3;
			if (cornerCount == 0)
			{
				continue;
			}
			Primitive& primitive = primitives.emplace_back();
			primitive.input = &input;
			primitive.result = &results[i];
			primitive.cornerCount = cornerCount;
			totalCornerCount += cornerCount;
			if (input.normals == nullptr)
			{
				normalJobCount += (cornerCount + CORNERS_PER_NORMAL_JOB - 1) / CORNERS_PER_NORMAL_JOB;
			}
		}

		//the largest first, so that no thread is left alone with one at the end
		std::sort(primitives.begin(), primitives.end(), [](const Primitive& a, const Primitive& b) { return a.cornerCount > b.cornerCount; });

		const size_t maxJobCount = primitives.size() + normalJobCount;
		if (threadCount == 0)
		{
			threadCount = totalCornerCount < MIN_CORNERS_FOR_THREADS ? 1 : std::clamp(size_t(std::thread::hardware_concurrency()), size_t(1), MAX_THREADS);
		}
		threadCount = std::min(threadCount, maxJobCount);
		const bool useThreads = threadCount > 1;

		JobSystem jobSystem;
		if (useThreads)
		{
			jobSystem.init(maxJobCount, 1, threadCount);
			jobSystem.reset();
		}

		Vector<NormalJob> normalJobs;
		normalJobs.reserve(normalJobCount);
		Vector<JobHandle> handles;
		handles.reserve(maxJobCount);
		auto run = [&](JobFunc func, void* userData, size_t firstDependency)
		{
			if (useThreads)
			{
				handles.push_back(jobSystem.submit(func, userData, handles.data() + firstDependency, handles.size() - firstDependency));
			}
			else
			{
				func(userData);
			}
		};
		for (Primitive& primitive : primitives)
		{
			const VertexGenerationInput& input = *primitive.input;
			const size_t firstHandle = handles.size();
			if (input.normals == nullptr)
			{
				primitive.result->normals.resize(primitive.cornerCount);
				primitive.result->sourceVertices.resize(primitive.cornerCount);
				primitive.result->indices.resize(primitive.cornerCount);
				if (input.uvs != nullptr)
				{
					primitive.cornerPositions.resize(primitive.cornerCount);
					primitive.cornerUVs.resize(primitive.cornerCount);
				}
				for (size_t first = 0; first < primitive.cornerCount; first += CORNERS_PER_NORMAL_JOB)
				{
					normalJobs.push_back({ &primitive, first, std::min(first + CORNERS_PER_NORMAL_JOB, primitive.cornerCount) });
					run(generateFlatNormals, &normalJobs.back(), handles.size());
				}
			}
			if (input.uvs != nullptr)
			{
				run(generateTangents, &primitive, firstHandle);
			}
		}
		for (const JobHandle& handle : handles)
		{
			jobSystem.wait(handle);
		}
		return true;
	}
}
