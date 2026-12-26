#include <Scene/Impl/CRenderableObject.h>
#include <Renderer/Renderer.h>

namespace YAPT
{
	

	CRenderableObject::CRenderableObject(Renderer* renderer, RefreshQueue<CRenderableObject>* refreshQueue)
		:m_refreshQueue(refreshQueue),
		m_renderer(renderer),
		m_rendererObject(nullptr),
		m_flags(RENDEROBJECT_FLAGS_DEFAULT),
		m_dirtyMask(0),
		m_refreshSlot(0)
	{
		getTransform().setDirtyCallback(CRenderableObject::transformChanged, this);
	}
	CRenderableObject::~CRenderableObject()
	{
		if (m_dirtyMask != 0)
		{
			m_refreshQueue->cancel(this, m_refreshSlot);
		}
	}

	void CRenderableObject::setMesh(Mesh* mesh)
	{
		m_mesh = mesh;
		setDirty(CRenderableObjectDirtyFlag_Mesh);
	}

	void CRenderableObject::setPoseSlot(PoseSlot* slot)
	{
		m_poseSlot = slot;
		setDirty(CRenderableObjectDirtyFlag_PoseSlot);
	}

	void CRenderableObject::setMaterials(Material** material, size_t materialCount)
	{
		m_materials.resize(materialCount);

		for (size_t i = 0; i < materialCount; ++i)
		{
			m_materials[i] = material[i];
		}

		setDirty(CRenderableObjectDirtyFlag_Material);
	}
	void CRenderableObject::setMaterial(Material* material, size_t materialIndex)
	{
		if (m_materials.size() <= materialIndex)
		{
			m_materials.resize(materialIndex + 1, nullptr);
		}

		m_materials[materialIndex] = material;
		setDirty(CRenderableObjectDirtyFlag_Material);
	}


	void CRenderableObject::setFlags(uint32_t flags)
	{
		m_flags = flags;
		setDirty(CRenderableObjectDirtyFlag_Flags);
	}

	void CRenderableObject::setDirty(uint32_t reason)
	{
		if (m_dirtyMask == 0)
		{
			m_refreshSlot = m_refreshQueue->add(this);
		}
		m_dirtyMask |= reason;
	}

	void CRenderableObject::transformChanged(void* ptr)
	{
		static_cast<CRenderableObject*>(ptr)->setDirty(CRenderableObjectDirtyFlag_Transform);
	}

	void CRenderableObject::refresh()
	{
		if ((CRenderableObjectDirtyFlag_Mesh | CRenderableObjectDirtyFlag_Material) & m_dirtyMask)
		{
			if (m_mesh.get() && m_materials.size() > 0)
			{
				if (!m_rendererObject)
				{
					m_rendererObject = m_renderer->createRenderObject();
					m_rendererObject->setMesh(m_mesh.get());
					m_rendererObject->setPoseSlot(m_poseSlot.get());
					m_rendererObject->setMaterials(m_materials.data(), m_materials.size());
					m_rendererObject->setTransform(getTransform().getMatrixWS());
					m_rendererObject->setFlags(m_flags);
					m_rendererObject->Release();
				}
				else
				{
					if (CRenderableObjectDirtyFlag_Mesh & m_dirtyMask)
					{
						m_rendererObject->setMesh(m_mesh.get());
					}
					if (CRenderableObjectDirtyFlag_Material & m_dirtyMask)
					{
						m_rendererObject->setMaterials(m_materials.data(), m_materials.size());
					}
				}
			}
			else
			{
				m_rendererObject = nullptr;
			}
		}

		if (CRenderableObjectDirtyFlag_PoseSlot & m_dirtyMask)
		{
			if (m_rendererObject)
			{
				m_rendererObject->setPoseSlot(m_poseSlot.get());
			}
		}

		if (CRenderableObjectDirtyFlag_Transform & m_dirtyMask)
		{
			if (m_rendererObject)
			{
				m_rendererObject->setTransform(getTransform().getMatrixWS());
			}
		}

		if (CRenderableObjectDirtyFlag_Flags & m_dirtyMask)
		{
			if (m_rendererObject)
			{
				m_rendererObject->setFlags(m_flags);
			}
		}


		m_dirtyMask = 0;
	}
}