#ifndef YAPT_MESH_H
#define YAPT_MESH_H

#include <Common/RCObject.h>
#include <Gfx/GfxBasicTypes.h>
#include <Math/AABB.h>
#include <Renderer/Meshlet.h>

namespace YAPT
{
	constexpr uint32_t VERTEX_STRIDE_TIGHTLY_PACKED = uint32_t(-1);

	struct VertexBufferLayout
	{
		Attribute* attributes;
		uint32_t attributeCount;
		uint32_t vertexStrideInBytes = VERTEX_STRIDE_TIGHTLY_PACKED;
	};

	struct SubmeshDefinition
	{
		SubmeshDefinition()
			:indexOffset(0),
			indexCount(0),
			vertexOffset(0),
			bounds(vec3(0.f), vec3(0.f)),
			meshlets(nullptr),
			meshletCount(0)
		{}
		SubmeshDefinition(size_t indexOffset, size_t indexCount, size_t vertexOffset, const vec3p& min, const vec3p& max)
			:indexOffset(indexOffset),
			indexCount(indexCount),
			vertexOffset(vertexOffset),
			bounds(min, max),
			meshlets(nullptr),
			meshletCount(0)
		{}

		// Ignored when meshlets are given, the submesh bounds are then the union of the meshlet bounds.
		AABB bounds;
		size_t indexOffset;
		size_t indexCount;
		size_t vertexOffset;

		// Optional. Must tile [0, indexCount) in order; copied by setSubmesh. Without meshlets the whole submesh is one meshlet.
		const MeshletDefinition* meshlets;
		size_t meshletCount;
	};

	class Buffer;
	class Mesh : public RCObject 
	{
	public:
		virtual void setSubmesh(size_t submeshIndex, const SubmeshDefinition& submeshDef) = 0;
		virtual size_t getSubmeshCount() const = 0;
		virtual void setVertexBuffer(size_t bufferIndex, Buffer* buffer, size_t offsetInBytes) = 0;
		virtual void setIndexBuffer(Buffer* buffer, size_t offsetInBytes) = 0;
	protected:
		virtual ~Mesh() {}
	};
}

#endif