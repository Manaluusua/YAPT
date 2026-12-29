#pragma once

#include <Scene/RenderableObject.h>
#include <Scene/Impl/RefreshQueue.h>
#include <Common/RCObjectPtr.h>
#include <Renderer/Material.h>
#include <Renderer/Mesh.h>
#include <Renderer/PoseSlot.h>
#include <Renderer/RenderObject.h>
#include <Scene/Transform.h>
#include <Common/Vector.h>

namespace YAPT
{
	class Renderer;
	class RenderObject;
	class CRenderableObject : public RenderableObject
	{
	public:

		enum CRenderableObjectDirtyFlag : uint32_t
		{
			CRenderableObjectDirtyFlag_Transform = YAPTBIT(0),
			CRenderableObjectDirtyFlag_Mesh = YAPTBIT(1),
			CRenderableObjectDirtyFlag_Material = YAPTBIT(2),
			CRenderableObjectDirtyFlag_Flags = YAPTBIT(3),
			CRenderableObjectDirtyFlag_PoseSlot = YAPTBIT(4)
		};

		CRenderableObject(Renderer* renderer, RefreshQueue<CRenderableObject>* refreshQueue);
		~CRenderableObject();

		virtual void setMesh(Mesh* mesh) final;
		virtual void setPoseSlot(PoseSlot* slot) final;
		virtual void setMaterials(Material** material, size_t materialCount) final;
		virtual void setMaterial(Material* material, size_t materialIndex) final;
		virtual void setFlags(uint32_t flags) final;
		virtual uint32_t getFlags() const final { return m_flags; }

		bool isDirty() const { return m_dirtyMask != 0; }

		void refresh();

	private:

		void setDirty(uint32_t reason);
		static void transformChanged(void* ptr);
		
		Renderer* m_renderer;
		RCObjectPtr<RefreshQueue<CRenderableObject>> m_refreshQueue;
		RCObjectPtr<RenderObject> m_rendererObject;
		RCObjectPtr<Mesh> m_mesh;
		RCObjectPtr<PoseSlot> m_poseSlot;
		Vector<RCObjectPtr<Material>> m_materials;
		uint32_t m_flags;
		uint32_t m_dirtyMask;
		size_t m_refreshSlot; //only valid while m_dirtyMask is set
	};
}