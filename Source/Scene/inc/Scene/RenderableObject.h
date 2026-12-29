#pragma once

#include "SceneObject.h"
namespace YAPT
{
	class Mesh;
	class Material;
	class PoseSlot;

	class RenderableObject : public SceneObject
	{
	public:
		virtual void setMesh(Mesh* mesh) = 0;
		//see RenderObject::setPoseSlot, nullptr shows the undeformed mesh
		virtual void setPoseSlot(PoseSlot* slot) = 0;
		virtual void setMaterials(Material** material, size_t materialCount) = 0;
		virtual void setMaterial(Material* material, size_t materialIndex) = 0;
		//RENDEROBJECT_FLAG_* (Renderer/RenderObject.h), RENDEROBJECT_FLAGS_DEFAULT initially
		virtual void setFlags(uint32_t flags) = 0;
		virtual uint32_t getFlags() const = 0;
		virtual ~RenderableObject(){}
	};
}