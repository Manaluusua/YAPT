//Generates normals and tangents for meshes that are made in code and compares them with values that are known or calculated here in double
//precision. Prints one line per test and exits with 0 when all of them pass. Release builds also print how long a large mesh takes.

#include <Renderer/VertexGeneration.h>
#include <Common/Vector.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

using namespace YAPT;

namespace
{
	constexpr size_t MAX_ERRORS_PRINTED = 5;
	constexpr double PI = 3.14159265358979323846;

	struct Mesh
	{
		Vector<vec3p> positions;
		Vector<vec3p> normals;
		Vector<vec2p> uvs;
		Vector<uint32_t> indices;

		uint32_t add(const vec3p& position, const vec3p& normal, const vec2p& uv)
		{
			positions.push_back(position);
			normals.push_back(normal);
			uvs.push_back(uv);
			return uint32_t(positions.size() - 1);
		}

		void addQuad(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
		{
			for (uint32_t index : { a, b, c, a, c, d })
			{
				indices.push_back(index);
			}
		}

		size_t getCornerCount() const { return (indices.empty() ? positions.size() : indices.size()) / 3 * 3; }
		uint32_t getVertex(size_t corner) const { return indices.empty() ? uint32_t(corner) : indices[corner]; }
	};

	enum Attributes { NORMALS = 1, UVS = 2 };

	VertexGenerationInput makeInput(const Mesh& mesh, int attributes)
	{
		VertexGenerationInput input;
		input.positions = mesh.positions.data();
		input.normals = attributes & NORMALS ? mesh.normals.data() : nullptr;
		input.uvs = attributes & UVS ? mesh.uvs.data() : nullptr;
		input.vertexCount = mesh.positions.size();
		input.indices = mesh.indices.empty() ? nullptr : mesh.indices.data();
		input.indexCount = mesh.indices.size();
		return input;
	}

	template<typename T>
	bool areEqual(const Vector<T>& a, const Vector<T>& b)
	{
		return a.size() == b.size() && (a.empty() || memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
	}

	//looks at the bits, because the compiler may assume that there are no NaNs
	template<typename T>
	bool areFinite(const Vector<T>& vectors)
	{
		for (size_t i = 0; i < vectors.size() * sizeof(T) / sizeof(uint32_t); ++i)
		{
			uint32_t bits;
			memcpy(&bits, reinterpret_cast<const uint8_t*>(vectors.data()) + i * sizeof(bits), sizeof(bits));
			if ((bits & 0x7F800000) == 0x7F800000) return false;
		}
		return true;
	}

	bool areEqual(const GeneratedVertices& a, const GeneratedVertices& b)
	{
		return areEqual(a.sourceVertices, b.sourceVertices) && areEqual(a.indices, b.indices) && areEqual(a.normals, b.normals) && areEqual(a.tangents, b.tangents);
	}

	class Test
	{
	public:
		void begin(const char* name)
		{
			end();
			m_name = name;
		}

		void end()
		{
			if (m_name != nullptr)
			{
				printf("  %s %s\n", m_errors == 0 ? "ok    " : "FAILED", m_name);
				m_failedCount += m_errors > 0;
			}
			m_name = nullptr;
			m_errors = 0;
		}

		void check(bool condition, const char* format, ...)
		{
			if (condition || ++m_errors > MAX_ERRORS_PRINTED) return;
			va_list args;
			va_start(args, format);
			printf("    %s: ", m_name);
			vprintf(format, args);
			printf("\n");
			va_end(args);
		}

		size_t getFailedCount() const { return m_failedCount; }

		//generates and checks everything that holds for any mesh
		GeneratedVertices generate(const Mesh& mesh, int attributes, size_t threadCount = 1)
		{
			const VertexGenerationInput input = makeInput(mesh, attributes);
			GeneratedVertices result;
			check(generateVertexAttributes(&input, &result, 1, threadCount), "generating failed");
			checkResult(mesh, attributes, result);
			return result;
		}

		void checkResult(const Mesh& mesh, int attributes, const GeneratedVertices& result)
		{
			const size_t vertexCount = result.sourceVertices.size();
			check(result.indices.size() == mesh.getCornerCount(), "%zu indices instead of %zu", result.indices.size(), mesh.getCornerCount());
			check(result.normals.size() == (attributes & NORMALS ? 0 : vertexCount), "%zu normals for %zu vertices", result.normals.size(), vertexCount);
			check(result.tangents.size() == (attributes & UVS ? vertexCount : 0), "%zu tangents for %zu vertices", result.tangents.size(), vertexCount);

			check(areFinite(result.normals) && areFinite(result.tangents), "there are NaNs or infinities");

			Vector<bool> isUsed(vertexCount, false);
			for (size_t corner = 0; corner < result.indices.size(); ++corner)
			{
				const uint32_t vertex = result.indices[corner];
				if (vertex >= vertexCount)
				{
					check(false, "index %u of %zu vertices", vertex, vertexCount);
					return;
				}
				isUsed[vertex] = true;
				check(result.sourceVertices[vertex] == mesh.getVertex(corner), "corner %zu was vertex %u and became %u", corner, mesh.getVertex(corner), result.sourceVertices[vertex]);
			}
			check(std::count(isUsed.begin(), isUsed.end(), false) == 0, "there are vertices without a triangle");

			for (const vec3p& normal : result.normals)
			{
				check(std::abs(glm::length(vec3(normal)) - 1.f) < 1e-5f, "normal %f %f %f", normal.x, normal.y, normal.z);
			}
			for (size_t i = 0; i < result.tangents.size(); ++i)
			{
				const vec4p& tangent = result.tangents[i];
				const vec3 normal(result.normals.empty() ? mesh.normals[result.sourceVertices[i]] : result.normals[i]);
				check(std::abs(glm::length(vec3(tangent)) - 1.f) < 1e-5f && std::abs(tangent.w) == 1.f, "tangent %f %f %f %f", tangent.x, tangent.y, tangent.z, tangent.w);
				check(std::abs(glm::dot(vec3(tangent), normal)) < 1e-4f, "tangent %f %f %f isn't perpendicular to normal %f %f %f", tangent.x, tangent.y, tangent.z, normal.x, normal.y, normal.z);
			}
			for (size_t corner = 0; corner < result.indices.size() && !result.tangents.empty(); corner += 3)
			{
				const float side = result.tangents[result.indices[corner]].w;
				check(side == result.tangents[result.indices[corner + 1]].w && side == result.tangents[result.indices[corner + 2]].w, "the corners of triangle %zu have different sides", corner / 3);
			}
		}

		void checkNear(const vec3& value, const glm::dvec3& expected, double tolerance, const char* name, size_t index)
		{
			check(glm::length(glm::dvec3(value) - expected) < tolerance, "%s %zu is %f %f %f instead of %f %f %f", name, index, value.x, value.y, value.z, expected.x, expected.y, expected.z);
		}

		//the bitangent has to point along -v, like in files
		void checkTangent(const vec4p& tangent, const vec3& normal, const glm::dvec3& alongU, const glm::dvec3& alongV, double tolerance, size_t index)
		{
			checkNear(vec3(tangent), alongU, tolerance, "tangent", index);
			const glm::dvec3 bitangent = glm::cross(glm::dvec3(normal), glm::dvec3(vec3(tangent))) * double(tangent.w);
			check(glm::dot(bitangent, alongV) < 0.0, "bitangent %zu points along +v", index);
		}

	private:
		const char* m_name = nullptr;
		size_t m_errors = 0;
		size_t m_failedCount = 0;
	};

	Mesh makeBox()
	{
		Mesh box;
		for (uint32_t i = 0; i < 8; ++i)
		{
			box.add(vec3p(i & 1 ? 2.f : -1.f, i & 2 ? 3.f : 0.f, i & 4 ? 0.5f : -0.5f), vec3p(0.f), vec2p(0.f));
		}
		box.addQuad(0, 4, 6, 2);
		box.addQuad(1, 3, 7, 5);
		box.addQuad(0, 1, 5, 4);
		box.addQuad(2, 6, 7, 3);
		box.addQuad(0, 2, 3, 1);
		box.addQuad(4, 5, 7, 6);
		return box;
	}

	//u goes around y, v from the top to the bottom like in an image
	Mesh makeSphere(uint32_t rings, uint32_t segments, bool withPoles)
	{
		Mesh sphere;
		for (uint32_t ring = 0; ring <= rings; ++ring)
		{
			const double inset = withPoles ? 0.0 : 0.1;
			const double v = inset + (1.0 - 2.0 * inset) * ring / rings;
			for (uint32_t segment = 0; segment <= segments; ++segment)
			{
				const double u = double(segment) / segments;
				const vec3p normal(float(std::sin(v * PI) * std::cos(u * 2.0 * PI)), float(std::cos(v * PI)), float(-std::sin(v * PI) * std::sin(u * 2.0 * PI)));
				sphere.add(normal, normal, vec2p(float(u), float(v)));
			}
		}
		for (uint32_t ring = 0; ring < rings; ++ring)
		{
			for (uint32_t segment = 0; segment < segments; ++segment)
			{
				const uint32_t first = ring * (segments + 1) + segment;
				sphere.addQuad(first, first + segments + 1, first + segments + 2, first + 1);
			}
		}
		return sphere;
	}

	Mesh makeRandomTriangles(uint32_t seed, size_t triangleCount, float size)
	{
		std::mt19937 random(seed);
		auto next = [&](float low, float high) { return low + (high - low) * float(random() & 0xFFFFFF) / float(0x1000000); };
		Mesh mesh;
		for (size_t i = 0; i < triangleCount * 3; ++i)
		{
			const float x = next(-1.f, 1.f), y = next(-1.f, 1.f), z = next(-1.f, 1.f);
			const float u = next(-1.f, 1.f);
			mesh.add(vec3p(x * size, y * size, z * size), vec3p(0.f), vec2p(u, next(-1.f, 1.f)));
		}
		return mesh;
	}

	void testBoxNormals(Test& test)
	{
		test.begin("flat normals of a box");
		const Mesh box = makeBox();
		const GeneratedVertices result = test.generate(box, 0);
		test.check(result.sourceVertices.size() == 36, "%zu vertices", result.sourceVertices.size());
		const glm::dvec3 expected[] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
		for (size_t corner = 0; corner < result.indices.size(); ++corner)
		{
			test.checkNear(vec3(result.normals[result.indices[corner]]), expected[corner / 6], 1e-7, "normal", corner);
		}
	}

	void testRandomTriangles(Test& test)
	{
		test.begin("random triangles without normals, large and tiny ones");
		for (float size : { 1000.f, 1.f, 1e-5f, 1e-12f })
		{
			const Mesh mesh = makeRandomTriangles(uint32_t(size) + 1, 2000, size);
			const GeneratedVertices normals = test.generate(mesh, 0);
			for (size_t first = 0; first < mesh.positions.size(); first += 3)
			{
				const glm::dvec3 a(mesh.positions[first]), b(mesh.positions[first + 1]), c(mesh.positions[first + 2]);
				const glm::dvec3 normal = glm::normalize(glm::cross(b - a, c - a));
				test.checkNear(vec3(normals.normals[first + 1]), normal, 1e-6, "normal", first + 1);
			}
			if (size < 1e-6f) continue;

			const GeneratedVertices tangents = test.generate(mesh, UVS);
			test.check(areEqual(normals.normals, tangents.normals), "the normals depend on the tangents");
			for (size_t first = 0; first < mesh.positions.size(); first += 3)
			{
				const glm::dvec3 a(mesh.positions[first]), ab = glm::dvec3(mesh.positions[first + 1]) - a, ac = glm::dvec3(mesh.positions[first + 2]) - a;
				const glm::dvec2 uv(mesh.uvs[first]), uvAB = glm::dvec2(mesh.uvs[first + 1]) - uv, uvAC = glm::dvec2(mesh.uvs[first + 2]) - uv;
				const double area = uvAB.x * uvAC.y - uvAB.y * uvAC.x;
				//rounding decides about the tangents of slivers
				if (std::abs(area) < 1e-2 || glm::length(glm::cross(glm::normalize(ab), glm::normalize(ac))) < 1e-2) continue;
				const glm::dvec3 alongU = glm::normalize((ab * uvAC.y - ac * uvAB.y) / area), alongV = (ac * uvAB.x - ab * uvAC.x) / area;
				test.checkTangent(tangents.tangents[first + 2], vec3(tangents.normals[first]), alongU, alongV, 2e-3, first + 2);
			}
		}
	}

	void testDegenerateTriangles(Test& test)
	{
		test.begin("triangles without an area, in space and in uv space");
		Mesh mesh = makeRandomTriangles(7, 1, 1.f);
		const vec3p a = mesh.positions[0], b = mesh.positions[1];
		const vec3p between = a + (b - a) * 0.5f;
		for (const vec3p& position : { a, a, a, a, b, b, a, b, between })
		{
			mesh.add(position, vec3p(0.f, 1.f, 0.f), vec2p(position.x, position.y));
		}
		test.generate(mesh, 0);
		test.generate(mesh, UVS);

		//normals of all directions, also the ones that tangents without uvs start from
		Mesh sphere = makeSphere(24, 48, true);
		const vec3p directions[] = { vec3p(0.36f, 0.48f, 0.8f), vec3p(0.8f, -0.6f, 0.f), vec3p(-0.36f, -0.48f, -0.8f), vec3p(1.f, 0.f, 0.f) };
		for (const vec3p& direction : directions)
		{
			for (uint32_t i = 0; i < 3; ++i)
			{
				sphere.indices.push_back(sphere.add(vec3p(float(i), float(i * i), 0.f), direction, vec2p(0.f)));
			}
		}
		for (const vec2p& uv : { vec2p(0.f), vec2p(0.3f, 0.7f) })
		{
			std::fill(sphere.uvs.begin(), sphere.uvs.end(), uv);
			const GeneratedVertices result = test.generate(sphere, NORMALS | UVS);
			test.check(result.sourceVertices.size() <= sphere.positions.size(), "vertices without uvs were split");
			test.generate(sphere, UVS);
		}
		//v is the same everywhere
		sphere = makeSphere(24, 48, true);
		for (vec2p& uv : sphere.uvs) uv.y = 0.25f;
		test.generate(sphere, NORMALS | UVS);
	}

	void testPlane(Test& test)
	{
		test.begin("tangents of a plane, also with unused vertices and incomplete triangles");
		Mesh plane;
		plane.add(vec3p(9.f), vec3p(0.f, 1.f, 0.f), vec2p(9.f));
		for (const vec2p& uv : { vec2p(0.f, 0.f), vec2p(0.f, 1.f), vec2p(1.f, 1.f), vec2p(1.f, 0.f) })
		{
			plane.add(vec3p(uv.x * 3.f, 0.f, uv.y * 2.f), vec3p(0.f, 1.f, 0.f), uv);
		}
		plane.addQuad(1, 2, 3, 4);
		plane.indices.push_back(1);
		const GeneratedVertices result = test.generate(plane, NORMALS | UVS);
		test.check(result.sourceVertices.size() == 4, "%zu vertices", result.sourceVertices.size());
		for (size_t i = 0; i < result.tangents.size(); ++i)
		{
			test.checkTangent(result.tangents[i], vec3(0.f, 1.f, 0.f), glm::dvec3(1, 0, 0), glm::dvec3(0, 0, 1), 1e-6, i);
			test.check(result.tangents[i].w == 1.f, "files have 1 here");
		}
	}

	void testMirroredMapping(Test& test)
	{
		test.begin("vertices are split where the mapping is mirrored");
		Mesh plane;
		for (uint32_t row = 0; row < 2; ++row)
		{
			for (uint32_t column = 0; column < 3; ++column)
			{
				plane.add(vec3p(float(column), 0.f, float(row)), vec3p(0.f, 1.f, 0.f), vec2p(column == 1 ? 1.f : 0.f, float(row)));
			}
		}
		plane.addQuad(0, 3, 4, 1);
		plane.addQuad(1, 4, 5, 2);
		const GeneratedVertices result = test.generate(plane, NORMALS | UVS);
		test.check(result.sourceVertices.size() == 8, "%zu vertices instead of 8", result.sourceVertices.size());
		for (size_t corner = 0; corner < result.indices.size(); ++corner)
		{
			const vec4p& tangent = result.tangents[result.indices[corner]];
			test.checkTangent(tangent, vec3(0.f, 1.f, 0.f), glm::dvec3(corner < 6 ? 1 : -1, 0, 0), glm::dvec3(0, 0, 1), 1e-6, corner);
			test.check(tangent.w == (corner < 6 ? 1.f : -1.f), "corner %zu has the side %f", corner, tangent.w);
		}
	}

	void testWeights(Test& test)
	{
		test.begin("tangents are weighted by the angle of a triangle, not by its area");
		Mesh fan;
		const vec3p up(0.f, 1.f, 0.f);
		//two right angles at the first vertex
		fan.add(vec3p(0.f), up, vec2p(0.f, 0.f));
		fan.add(vec3p(0.f, 0.f, 1.f), up, vec2p(0.f, 1.f));
		fan.add(vec3p(1.f, 0.f, 0.f), up, vec2p(1.f, 0.5f));
		fan.add(vec3p(0.f, 0.f, -5.f), up, vec2p(0.f, -2.f));
		for (uint32_t index : { 0, 1, 2, 0, 2, 3 })
		{
			fan.indices.push_back(index);
		}
		const GeneratedVertices result = test.generate(fan, NORMALS | UVS);
		const glm::dvec3 expected = glm::normalize(glm::dvec3(1.0, 0.0, -0.5)) + glm::normalize(glm::dvec3(1.0, 0.0, -1.25));
		test.checkNear(vec3(result.tangents[result.indices[0]]), glm::normalize(expected), 1e-3, "tangent", 0);
	}

	void testSphere(Test& test)
	{
		test.begin("tangents of a sphere");
		const Mesh sphere = makeSphere(64, 128, false);
		const GeneratedVertices result = test.generate(sphere, NORMALS | UVS);
		test.check(result.sourceVertices.size() == sphere.positions.size(), "%zu vertices became %zu", sphere.positions.size(), result.sourceVertices.size());
		for (size_t i = 0; i < result.tangents.size(); ++i)
		{
			const uint32_t source = result.sourceVertices[i];
			const double angle = sphere.uvs[source].x * 2.0 * PI, v = sphere.uvs[source].y * PI;
			const glm::dvec3 alongU(-std::sin(angle), 0.0, -std::cos(angle)), alongV(std::cos(v) * std::cos(angle), -std::sin(v), -std::cos(v) * std::sin(angle));
			//only triangles on one side count at the seam and at the edges
			test.checkTangent(result.tangents[i], vec3(sphere.normals[source]), alongU, alongV, 0.03, i);
		}
		test.generate(makeSphere(64, 128, true), NORMALS | UVS);
	}

	void testLayouts(Test& test)
	{
		test.begin("interleaved vertices and missing indices give the same");
		struct Vertex
		{
			vec2p uv;
			vec3p normal;
			uint32_t other;
			vec3p position;
		};
		const Mesh sphere = makeSphere(16, 32, true);
		Vector<Vertex> vertices;
		Mesh unpacked;
		for (size_t i = 0; i < sphere.positions.size(); ++i)
		{
			vertices.push_back({ sphere.uvs[i], sphere.normals[i], 0x7FC00000, sphere.positions[i] });
		}
		for (uint32_t index : sphere.indices)
		{
			unpacked.add(sphere.positions[index], sphere.normals[index], sphere.uvs[index]);
		}

		for (int attributes : { 0, int(UVS), NORMALS | UVS })
		{
			const GeneratedVertices expected = test.generate(sphere, attributes);
			VertexGenerationInput input = makeInput(sphere, attributes);
			input.positions = &vertices[0].position;
			input.normals = input.normals != nullptr ? &vertices[0].normal : nullptr;
			input.uvs = input.uvs != nullptr ? &vertices[0].uv : nullptr;
			input.positionStrideInBytes = input.normalStrideInBytes = input.uvStrideInBytes = sizeof(Vertex);
			GeneratedVertices result;
			test.check(generateVertexAttributes(&input, &result, 1), "generating failed");
			test.check(areEqual(result, expected), "interleaved vertices give something else, attributes %d", attributes);

			const GeneratedVertices withoutIndices = test.generate(unpacked, attributes);
			for (size_t corner = 0; corner < expected.indices.size(); ++corner)
			{
				const uint32_t a = expected.indices[corner], b = withoutIndices.indices[corner];
				test.check(expected.normals.empty() || expected.normals[a] == withoutIndices.normals[b], "another normal without indices at corner %zu", corner);
				test.check(expected.tangents.empty() || expected.tangents[a] == withoutIndices.tangents[b], "another tangent without indices at corner %zu", corner);
			}
		}
	}

	void testThreads(Test& test)
	{
		test.begin("one thread and eight give the same bits");
		Vector<Mesh> meshes;
		Vector<int> attributes;
		meshes.push_back(makeSphere(200, 400, true)); //its normals take several jobs
		attributes.push_back(UVS);
		meshes.push_back(makeSphere(200, 300, true));
		attributes.push_back(0);
		for (uint32_t i = 0; i < 40; ++i)
		{
			meshes.push_back(i % 3 == 0 ? makeRandomTriangles(i, 1 + i * 50, 1.f) : makeSphere(3 + i, 5 + i, true));
			attributes.push_back(i % 3 == 0 ? UVS : NORMALS | UVS);
		}
		meshes.push_back(Mesh());
		attributes.push_back(UVS);

		Vector<VertexGenerationInput> inputs;
		for (size_t i = 0; i < meshes.size(); ++i)
		{
			inputs.push_back(makeInput(meshes[i], attributes[i]));
		}
		Vector<GeneratedVertices> expected(inputs.size());
		test.check(generateVertexAttributes(inputs.data(), expected.data(), inputs.size(), 1), "generating with one thread failed");
		for (size_t i = 0; i < meshes.size(); ++i)
		{
			test.checkResult(meshes[i], attributes[i], expected[i]);
		}
		for (size_t run = 0; run < 20; ++run)
		{
			//results that are used again
			Vector<GeneratedVertices> results = expected;
			test.check(generateVertexAttributes(inputs.data(), results.data(), inputs.size(), run % 2 == 0 ? 8 : 0), "generating with threads failed");
			for (size_t i = 0; i < inputs.size(); ++i)
			{
				test.check(areEqual(results[i], expected[i]), "mesh %zu of run %zu is different", i, run);
			}
		}
	}

	void testInvalidIndices(Test& test)
	{
		test.begin("indices that are out of range are refused");
		Mesh box = makeBox();
		box.indices[17] = 8;
		VertexGenerationInput input = makeInput(box, UVS);
		GeneratedVertices result;
		test.check(!generateVertexAttributes(&input, &result, 1), "index 8 of 8 vertices was accepted");
		box.indices[17] = 7;
		test.check(generateVertexAttributes(&input, &result, 1), "index 7 of 8 vertices was refused");
		test.check(generateVertexAttributes(nullptr, nullptr, 0), "no meshes at all failed");
	}

#ifdef NDEBUG
	void printTimes()
	{
		const Mesh sphere = makeSphere(707, 707, true);
		Vector<VertexGenerationInput> parts;
		const size_t partSize = sphere.indices.size() / 3 / 32 * 3;
		for (size_t i = 0; i < 32; ++i)
		{
			parts.push_back(makeInput(sphere, UVS));
			parts.back().indices += i * partSize;
			parts.back().indexCount = partSize;
		}
		const VertexGenerationInput whole[] = { makeInput(sphere, 0), makeInput(sphere, UVS), makeInput(sphere, NORMALS | UVS) };
		const char* const names[] = { "normals", "normals and tangents", "tangents", "normals and tangents in 32 parts" };
		printf("  %zu triangles, best of 5:\n", sphere.indices.size() / 3);
		for (size_t i = 0; i < 4; ++i)
		{
			double best[2] = { 1e9, 1e9 };
			for (size_t run = 0; run < 10; ++run)
			{
				Vector<GeneratedVertices> results(parts.size());
				const auto start = std::chrono::steady_clock::now();
				generateVertexAttributes(i < 3 ? &whole[i] : parts.data(), results.data(), i < 3 ? 1 : parts.size(), run % 2 == 0 ? 1 : 0);
				best[run % 2] = std::min(best[run % 2], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
			}
			printf("    %-34s one thread %7.1f ms, several %7.1f ms\n", names[i], best[0], best[1]);
		}
	}
#endif
}

int main()
{
	Test test;
	testBoxNormals(test);
	testRandomTriangles(test);
	testDegenerateTriangles(test);
	testPlane(test);
	testMirroredMapping(test);
	testWeights(test);
	testSphere(test);
	testLayouts(test);
	testThreads(test);
	testInvalidIndices(test);
	test.end();
#ifdef NDEBUG
	printTimes();
#endif
	printf("%s\n", test.getFailedCount() == 0 ? "PASSED" : "FAILED");
	return test.getFailedCount() == 0 ? 0 : 1;
}
