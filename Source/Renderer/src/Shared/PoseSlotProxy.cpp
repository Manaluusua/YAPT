#include <Renderer/Shared/PoseSlotProxy.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/SyncPointCheck.h>
#include <string.h>

namespace YAPT
{
	PoseSlotProxy::PoseSlotProxy(PoseSlotManager* mngr, Mesh* const* meshes, const std::vector<PoseSlotMesh>& streams, size_t jointCount, const SkinnedVertexRange& vertices)
		:m_mngr(mngr),
		m_jointCount(jointCount),
		m_bounds(AABB::createEmpty()),
		m_usesMeshBounds(true),
		_streams(streams),
		_vertices(vertices),
		_state(POSESLOTSTATE_NOCHANGES),
		_id(InvalidPoseSlotId)
	{
		m_meshes.assign(meshes, meshes + streams.size());

		mat3x4p identity;
		identity.rows[0] = vec4p(1.f, 0.f, 0.f, 0.f);
		identity.rows[1] = vec4p(0.f, 1.f, 0.f, 0.f);
		identity.rows[2] = vec4p(0.f, 0.f, 1.f, 0.f);
		m_jointMatrices.assign(jointCount, identity);
	}

	PoseSlotProxy::~PoseSlotProxy()
	{

	}

	Mesh* PoseSlotProxy::getMesh(size_t index) const
	{
		assert(index < m_meshes.size());
		return m_meshes[index].get();
	}

	void PoseSlotProxy::setPose(const mat3x4p* jointMatrices, size_t jointCount, const AABB& bounds)
	{
		YAPT_RENDERER_CALL();
		assert(jointCount == m_jointCount);
		memcpy(m_jointMatrices.data(), jointMatrices, m_jointCount * sizeof(mat3x4p));
		m_bounds = bounds;
		m_usesMeshBounds = false;
		m_mngr->poseChanged(this);
	}

	PoseSlotId PoseSlotProxy::getID() const
	{
		return _id;
	}

	void PoseSlotProxy::allReferencesReleased()
	{
		m_mngr->poseSlotReleased(this);
	}
}
