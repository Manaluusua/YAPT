#include <Renderer/Shared/RenderObjectProxy.h>
#include <Renderer/Material.h>
#include <Renderer/Mesh.h>
#include <Renderer/PoseSlot.h>


namespace YAPT
{
	RenderObjectProxy::RenderObjectProxy(RenderObjectManager* mngr)
		:m_transform(1.f),
		m_flags(RENDEROBJECT_FLAGS_DEFAULT),
		m_mngr(mngr),
		_id(InvalidRenderObjectId)

	{

	}
	RenderObjectProxy::~RenderObjectProxy()
	{

	}

	void RenderObjectProxy::setMesh(Mesh* mesh)
	{
		m_mesh = mesh;
		m_mngr->renderObjectChanged(this);
		_renderObjectState |= RENDEROBJECTSTATE_MESH_CHANGED;
	}

	void RenderObjectProxy::setPoseSlot(PoseSlot* slot)
	{
		if (m_poseSlot.get() == slot) return;

		m_poseSlot = slot;
		m_mngr->renderObjectChanged(this);
		_renderObjectState |= RENDEROBJECTSTATE_POSE_SLOT_CHANGED;
	}

	void RenderObjectProxy::setMaterials(RCObjectPtr<Material>* materials, size_t materialCount)
	{
		m_materials.resize(materialCount);

		for (size_t i = 0; i < materialCount; ++i)
		{
			m_materials[i] = materials[i];
		}
		m_mngr->renderObjectChanged(this);
		_renderObjectState |= RENDEROBJECTSTATE_MATERIAL_CHANGED;
	}

	void RenderObjectProxy::setTransform(const mat4& transform)
	{
		if (m_transform == transform) return;

		m_transform = transform;
		m_mngr->renderObjectChanged(this);
		_renderObjectState |= RENDEROBJECTSTATE_TRANSFORM_CHANGED;
	}


	void RenderObjectProxy::setFlags(uint32_t flags)
	{
		m_flags = flags;
		m_mngr->renderObjectChanged(this);
		_renderObjectState |= RENDEROBJECTSTATE_FLAGS_CHANGED;
	}

	void RenderObjectProxy::allReferencesReleased()
	{
		m_mngr->renderObjectReleased(this);
	}
}