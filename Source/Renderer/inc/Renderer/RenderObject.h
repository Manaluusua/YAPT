#ifndef YAPT_RENDEROBJECT_H
#define YAPT_RENDEROBJECT_H
#include <Common/RCObject.h>
#include <Common/RCObjectPtr.h>
#include <Math/Math.h>
#include <renderObjectFlags.h>
namespace YAPT
{
	class Mesh;
	class Material;

	class RenderObject : public RCObject
	{
	public:
		virtual void setMesh(Mesh* mesh) = 0;
		virtual void setTransform(const mat4& transform) = 0;

		virtual void setMaterials(RCObjectPtr<Material>* materials, size_t materialCount) = 0;

		//RENDEROBJECT_FLAG_* bits, RENDEROBJECT_FLAGS_DEFAULT initially
		virtual void setFlags(uint32_t flags) = 0;
		virtual uint32_t getFlags() const = 0;
		virtual ~RenderObject(){}
	};
}

#endif