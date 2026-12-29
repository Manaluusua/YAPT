#pragma once

#include <Renderer/Shared/BufferImpl.h>
#include <Renderer/CommonDefines.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <Gfx/GfxApi.h>
#include <Renderer/Mesh.h>
#include <Common/BubbleArray.h>
namespace YAPT
{
	typedef size_t MeshIndex;
	constexpr MeshIndex InvalidMeshIndex = InvalidBubbleArrayIndex;

	typedef uint64_t MeshLayoutID;
	struct VertexBufferConfiguration
	{
		Vector<Attribute> attributes;
		Vector<uint32_t> offsetFromVertexStart;
		uint32_t stride;
	};

	struct AttributeMapping
	{
		bool isValid() const
		{
			return bufferIndex != uint32_t(-1) && attributeIndex != uint32_t(-1);
		}

		uint32_t bufferIndex = uint32_t(-1);
		uint32_t attributeIndex = uint32_t(-1);
	};

	struct MeshLayoutInfo
	{
		Vector<VertexBufferConfiguration> vertexBufferConfigurations;
		size_t numberOfVertices;

		AttributeMapping position0;
		AttributeMapping normal0;
		AttributeMapping tangent0;
		AttributeMapping uv0;
		AttributeMapping joints0;
		AttributeMapping weights0;
		AttributeMapping joints1;
		AttributeMapping weights1;
	};

	struct MeshBufferBinding
	{
		RCObjectPtr<BufferImpl> buffer;
		BufferViewHandle bufferView;
		size_t offsetInBytes;
	};

	class MeshInternal
	{
	public:
		MeshInternal(MeshIndex id, GfxApiHandle gfx, MeshLayoutID layoutID, const MeshLayoutInfo& data, size_t submeshCount, bool use16BitIndices);

		void setVertexBuffer(size_t bufferIndex, BufferImpl* buffer, size_t offsetInBytes);
		void setIndexBuffer(BufferImpl* buffer, size_t offsetInBytes);

		RENDERER_MODULE_INTERFACE const MeshBufferBinding& getVertexBuffer(size_t index) const;
		RENDERER_MODULE_INTERFACE const MeshBufferBinding& getIndexBuffer() const;

		RENDERER_MODULE_INTERFACE const MeshLayoutInfo& getLayoutInfo() const;

		RENDERER_MODULE_INTERFACE size_t getSubmeshCount() const;
		RENDERER_MODULE_INTERFACE const SubmeshDefinition& getSubmesh(size_t subMeshIndex) const;
		void setSubmesh(size_t subMeshIndex, const SubmeshDefinition& range, const Vector<MeshletDefinition>& meshlets);

		// Always at least one meshlet per submesh.
		const Vector<MeshletDefinition>& getSubmeshMeshlets(size_t subMeshIndex) const
		{
			assert(subMeshIndex < getSubmeshCount());
			return m_submeshMeshlets[subMeshIndex];
		}

		//the submesh's meshlets as uploaded, SubmeshDefinition::meshletCount is not kept
		RENDERER_MODULE_INTERFACE size_t getSubmeshMeshletCount(size_t subMeshIndex) const;

		void updateBounds();
		RENDERER_MODULE_INTERFACE const AABB& getBounds() const;

		RENDERER_MODULE_INTERFACE MeshLayoutID getMeshLayoutID() const;

		RENDERER_MODULE_INTERFACE ResourceFormat getIndexBufferFormat() const;
		RENDERER_MODULE_INTERFACE MeshIndex getID() const;

	private:
		
		GfxApiHandle m_gfx;
		MeshLayoutInfo m_info;
		Vector<MeshBufferBinding> m_vertexBuffers;
		MeshBufferBinding m_indexBuffer;
		Vector<SubmeshDefinition> m_SubmeshRanges;
		Vector<Vector<MeshletDefinition>> m_submeshMeshlets;
		AABB m_bounds;
		MeshLayoutID m_meshLayoutId;
		ResourceFormat m_indexFormat;
		const MeshIndex m_id;
	};
}

