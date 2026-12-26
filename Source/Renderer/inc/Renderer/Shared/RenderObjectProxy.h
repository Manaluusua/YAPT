#pragma once
#include <vector>

#include <Renderer/RenderObject.h>
#include <Renderer/Shared/RenderObjectManager.h>
#include <Gfx/GfxBasicTypes.h>

namespace YAPT
{
	class RenderObjectProxy : public RenderObject
	{
		friend class RenderObjectManager;
	public:

		enum RenderObjectState
		{
			RENDEROBJECTSTATE_NOCHANGES = 0,
			RENDEROBJECTSTATE_CREATED = YAPTBIT(1),
			RENDEROBJECTSTATE_MODIFIED = YAPTBIT(2),
			RENDEROBJECTSTATE_DESTROYED = YAPTBIT(3),

			RENDEROBJECTSTATE_POSE_SLOT_CHANGED = YAPTBIT(27),
			RENDEROBJECTSTATE_FLAGS_CHANGED = YAPTBIT(28),
			RENDEROBJECTSTATE_MATERIAL_CHANGED = YAPTBIT(29),
			RENDEROBJECTSTATE_MESH_CHANGED = YAPTBIT(30),
			RENDEROBJECTSTATE_TRANSFORM_CHANGED = YAPTBIT(31)
		};

		RenderObjectProxy(RenderObjectManager* mngr);
		virtual ~RenderObjectProxy();

		virtual void setMesh(Mesh* mesh) final;
		virtual void setPoseSlot(PoseSlot* slot) final;
		virtual void setTransform(const mat4& transform) final;

		virtual void setMaterials(RCObjectPtr<Material>* materials, size_t materialCount) final;

		virtual void setFlags(uint32_t flags) final;
		virtual uint32_t getFlags() const final { return m_flags; }

	protected:
		virtual void allReferencesReleased() final;

	private:

		RCObjectPtr<Mesh> m_mesh;
		RCObjectPtr<PoseSlot> m_poseSlot;
		std::vector<RCObjectPtr<Material>> m_materials;
		mat4 m_transform;
		uint32_t m_flags;

		//what the committed entry renders, kept alive until the entry is updated or destroyed
		RCObjectPtr<Mesh> m_committedMesh;
		RCObjectPtr<PoseSlot> m_committedPoseSlot;
		std::vector<RCObjectPtr<Material>> m_committedMaterials;

		RenderObjectManager* m_mngr;

		size_t _renderObjectState;
		RenderObjectId _id;
	};
}
