#include <Renderer/Shared/MeshInternal.h>
#include <assert.h>
namespace YAPT
{
	MeshInternal::MeshInternal(MeshIndex id, GfxApiHandle gfx, MeshLayoutID layoutID, const MeshLayoutInfo& data, size_t submeshCount, bool use16BitIndices)
		:m_id(id),
		m_gfx(gfx),
		m_meshLayoutId(id),
		m_indexFormat(use16BitIndices ? ResourceFormat::R16_UINT : ResourceFormat::R32_UINT),
		m_info(data)
	{
		m_vertexBuffers.resize(m_info.vertexBufferConfigurations.size());
		m_SubmeshRanges.resize(submeshCount);
		m_submeshMeshlets.resize(submeshCount);
		m_bounds = AABB(vec3(0.f), vec3(0.f));
	}

	void MeshInternal::setSubmesh(size_t subMeshIndex, const SubmeshDefinition& range, const std::vector<MeshletDefinition>& meshlets)
	{
		assert(subMeshIndex < getSubmeshCount());
		m_SubmeshRanges[subMeshIndex] = range;

		std::vector<MeshletDefinition>& dst = m_submeshMeshlets[subMeshIndex];
		if (!meshlets.empty())
		{
			dst = meshlets;
			return;
		}

		AABB bounds = range.bounds;
		MeshletDefinition whole;
		whole.firstIndex = 0;
		whole.triangleCount = uint32_t(range.indexCount / 3);
		whole.boundsMin = vec3p(bounds.min);
		whole.boundsMax = vec3p(bounds.max);
		whole.sphereCenter = vec3p(bounds.center());
		whole.sphereRadius = bounds.radius();
		whole.coneAxis = vec3p(0.f, 0.f, 1.f);
		whole.coneCutoff = 1.f;
		dst.assign(1, whole);
	}

	void MeshInternal::updateBounds()
	{
		AABB bounds = AABB::createEmpty();
		for (const SubmeshDefinition& sm : m_SubmeshRanges)
		{
			bounds.encapsulate(sm.bounds);
		}
		m_bounds = bounds.isEmpty() ? AABB(vec3(0.f), vec3(0.f)) : bounds;
	}

	void MeshInternal::setVertexBuffer(size_t bufferIndex, BufferImpl* buffer, size_t offsetInBytes)
	{
		assert(bufferIndex < m_vertexBuffers.size());
		BufferViewDesc viewDesc{};
		viewDesc.offsetInBytes = offsetInBytes;
		BufferViewHandle view = Gfx::getBufferView(m_gfx, buffer->getResourceHandle(), viewDesc);

		m_vertexBuffers[bufferIndex] = { buffer, view, offsetInBytes };
	}

	void MeshInternal::setIndexBuffer(BufferImpl* buffer, size_t offsetInBytes)
	{
		BufferViewDesc viewDesc{};
		viewDesc.offsetInBytes = offsetInBytes;
		viewDesc.nonStructuredFormat = m_indexFormat;
		BufferViewHandle view = Gfx::getBufferView(m_gfx, buffer->getResourceHandle(), viewDesc);

		m_indexBuffer = { buffer,view, offsetInBytes };
	}

	const MeshBufferBinding& MeshInternal::getVertexBuffer(size_t index) const
	{
		return m_vertexBuffers[index];
	}
	const MeshBufferBinding& MeshInternal::getIndexBuffer() const
	{
		return m_indexBuffer;
	}

	const MeshLayoutInfo& MeshInternal::getLayoutInfo() const
	{
		return m_info;
	}

	size_t MeshInternal::getSubmeshCount() const
	{
		return m_SubmeshRanges.size();
	}

	const SubmeshDefinition& MeshInternal::getSubmesh(size_t subMeshIndex) const
	{ 
		assert(subMeshIndex < getSubmeshCount());
		return m_SubmeshRanges[subMeshIndex];
	}

	size_t MeshInternal::getSubmeshMeshletCount(size_t subMeshIndex) const
	{
		return getSubmeshMeshlets(subMeshIndex).size();
	}

	const AABB& MeshInternal::getBounds() const
	{
		return m_bounds;
	}

	MeshLayoutID MeshInternal::getMeshLayoutID() const
	{
		return m_meshLayoutId;
	}

	ResourceFormat MeshInternal::getIndexBufferFormat() const
	{
		return m_indexFormat;
	}

	MeshIndex MeshInternal::getID() const
	{
		return m_id;
	}
}
