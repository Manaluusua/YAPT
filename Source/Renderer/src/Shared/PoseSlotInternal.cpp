#include <Renderer/Shared/PoseSlotInternal.h>

namespace YAPT
{
	PoseSlotInternal::PoseSlotInternal(PoseSlotId id, const SkinnedVertexRange& vertices, const Vector<PoseSlotMesh>& meshes)
		:m_id(id),
		m_vertices(vertices),
		m_meshes(meshes),
		m_bounds(AABB::createEmpty()),
		m_usesMeshBounds(true),
		m_poseVersion(0),
		m_skinnedFrame(0),
		m_isFirstSkinning(true)
	{

	}

	PoseSlotId PoseSlotInternal::getID() const
	{
		return m_id;
	}

	const SkinnedVertexRange& PoseSlotInternal::getVertexRange() const
	{
		return m_vertices;
	}

	size_t PoseSlotInternal::getMeshCount() const
	{
		return m_meshes.size();
	}

	const PoseSlotMesh& PoseSlotInternal::getMesh(size_t index) const
	{
		assert(index < m_meshes.size());
		return m_meshes[index];
	}

	size_t PoseSlotInternal::getJointCount() const
	{
		return m_jointMatrices.size();
	}

	const mat3x4p* PoseSlotInternal::getJointMatrices() const
	{
		return m_jointMatrices.data();
	}

	const AABB& PoseSlotInternal::getBounds() const
	{
		return m_bounds;
	}

	uint64_t PoseSlotInternal::getPoseVersion() const
	{
		return m_poseVersion;
	}

	uint32_t PoseSlotInternal::getSkinnedFrame() const
	{
		return m_skinnedFrame;
	}

	bool PoseSlotInternal::isFirstSkinning() const
	{
		return m_isFirstSkinning;
	}
}
