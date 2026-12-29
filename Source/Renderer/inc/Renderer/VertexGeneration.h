#pragma once

#include <Renderer/CommonDefines.h>
#include <Common/Vector.h>
#include <Math/Math.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	// A triangle list that lacks normals (flat ones are generated), tangents (generated if there are uvs) or both.
	struct VertexGenerationInput
	{
		const void* positions = nullptr; // three floats per vertex
		size_t positionStrideInBytes = 12;
		const void* normals = nullptr; // three floats per vertex or nullptr
		size_t normalStrideInBytes = 12;
		const void* uvs = nullptr; // two floats per vertex or nullptr
		size_t uvStrideInBytes = 8;
		size_t vertexCount = 0;

		const uint32_t* indices = nullptr; // nullptr: every three vertices are a triangle
		size_t indexCount = 0;
	};

	// Triangles stay in order, but their corners get vertices of their own where normals or tangents differ.
	struct GeneratedVertices
	{
		Vector<uint32_t> sourceVertices; // for every new vertex the one of the input that the other attributes come from
		Vector<uint32_t> indices;
		Vector<vec3p> normals; // empty if the input has normals
		Vector<vec4p> tangents; // empty if the input has no uvs. As in glTF files: cross(normal, tangent.xyz) * tangent.w points along -v
	};

	// Fills one result per input. Uses threads of its own and may be called on any thread. With threadCount 0 their number depends on the work,
	// the results never do. Returns false and logs an error if an index is out of range.
	RENDERER_MODULE_INTERFACE bool generateVertexAttributes(const VertexGenerationInput* inputs, GeneratedVertices* results, size_t count, size_t threadCount = 0);
}
