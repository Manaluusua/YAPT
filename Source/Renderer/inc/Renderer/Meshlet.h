#pragma once

#include <Math/Math.h>
#include <Common/RCObject.h>
#include <Gfx/GfxBasicTypes.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	// A contiguous range of a submesh's index buffer. Layout matches the GPU meshlet buffer entry.
	struct MeshletDefinition
	{
		vec3p boundsMin;
		uint32_t firstIndex; // relative to the submesh's indexOffset
		vec3p boundsMax;
		uint32_t triangleCount;
		vec3p sphereCenter;
		float sphereRadius;
		vec3p coneAxis;
		float coneCutoff; // cos(angle/2); 1 or more means the cone can not be used for culling
	};
	static_assert(sizeof(MeshletDefinition) == 64, "MeshletDefinition must match MESHLET_GPU_ENTRY_SIZE_IN_BYTES");

	// Source data of one submesh. Indices are relative to the submesh's vertexOffset, positions point at that vertex.
	struct MeshletBuildInput
	{
		const void* indices = nullptr;
		size_t indexCount = 0;
		bool use16BitIndices = false;

		const void* positions = nullptr;
		size_t positionStrideInBytes = 12;
		size_t vertexCount = 0;
		ResourceFormat positionFormat = ResourceFormat::RGB32_SFLOAT;
	};

	// Reordered indices (same format as the input) and the meshlets covering them.
	class MeshletBuildResult : public RCObject
	{
	public:
		virtual const void* getIndices() const = 0;
		virtual size_t getIndexCount() const = 0;
		virtual bool uses16BitIndices() const = 0;
		virtual const MeshletDefinition* getMeshlets() const = 0;
		virtual size_t getMeshletCount() const = 0;
		virtual vec3p getBoundsMin() const = 0;
		virtual vec3p getBoundsMax() const = 0;
	};

	class Mesh;
	class Buffer;

	// Fire and forget build: once done, the reordered indices are uploaded to indexBuffer and the submesh is set on the mesh.
	struct MeshletAsyncBuildRequest
	{
		Mesh* mesh = nullptr;
		size_t submeshIndex = 0;
		size_t indexOffset = 0;
		size_t vertexOffset = 0;

		Buffer* indexBuffer = nullptr;
		size_t indexBufferOffsetInBytes = 0; // where the submesh's indices start in indexBuffer

		MeshletBuildInput input;

		// Without releaseData the input is copied. Otherwise the data must stay valid until releaseData is called,
		// which happens on the thread calling Renderer::render (or during renderer shutdown).
		void (*releaseData)(void* userData) = nullptr;
		void* userData = nullptr;
	};
}
