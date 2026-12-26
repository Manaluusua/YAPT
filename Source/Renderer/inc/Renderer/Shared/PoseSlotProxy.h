#pragma once

#include <Renderer/PoseSlot.h>
#include <Renderer/Mesh.h>
#include <Renderer/Shared/PoseSlotInternal.h>
#include <Common/RCObjectPtr.h>
#include <vector>

namespace YAPT
{
	class PoseSlotManager;

	class PoseSlotProxy : public PoseSlot
	{
		friend class PoseSlotManager;
	public:

		enum PoseSlotState
		{
			POSESLOTSTATE_NOCHANGES = 0,
			POSESLOTSTATE_CREATED = YAPTBIT(1),
			POSESLOTSTATE_POSE_CHANGED = YAPTBIT(2),
			POSESLOTSTATE_DESTROYED = YAPTBIT(3)
		};

		PoseSlotProxy(PoseSlotManager* mngr, Mesh* const* meshes, const std::vector<PoseSlotMesh>& streams, size_t jointCount, const SkinnedVertexRange& vertices);
		virtual ~PoseSlotProxy();

		virtual size_t getMeshCount() const final { return m_meshes.size(); }
		virtual Mesh* getMesh(size_t index) const final;
		virtual size_t getJointCount() const final { return m_jointCount; }
		virtual void setPose(const mat3x4p* jointMatrices, size_t jointCount, const AABB& bounds) final;

		//a new slot waits until its meshes are committed, InvalidPoseSlotId before that
		RENDERER_MODULE_INTERFACE PoseSlotId getID() const;
		bool isCommitted() const { return _id != InvalidPoseSlotId; }

	protected:
		virtual void allReferencesReleased() final;

	private:
		PoseSlotManager* m_mngr;
		std::vector<RCPtr<Mesh>> m_meshes;
		size_t m_jointCount;

		std::vector<mat3x4p> m_jointMatrices;
		AABB m_bounds;
		bool m_usesMeshBounds;

		//Handled by PoseSlotManager
		std::vector<PoseSlotMesh> _streams;
		SkinnedVertexRange _vertices;
		size_t _state;
		PoseSlotId _id;
	};
}
