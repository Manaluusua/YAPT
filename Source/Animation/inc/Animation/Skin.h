#pragma once

#include <Animation/CommonDefines.h>
#include <Common/RCObject.h>
#include <Math/Math.h>
#include <stddef.h>
#include <stdint.h>

namespace YAPT
{
	class Skeleton;

	//the bones that move the vertices of one or more meshes
	class Skin : public RCObject
	{
	public:
		virtual Skeleton* getSkeleton() const = 0;
		virtual size_t getJointCount() const = 0;
		virtual uint32_t getJointBone(size_t joint) const = 0;

		/**
			Call once per mesh, before an animator uses the skin: the bounds of its poses contain these vertices.
			jointsAndWeights has the layout of the mesh's extra vertex buffer, see Renderer::createPoseSlot. influencesPerVertex is 4 or 8.
		*/
		virtual void addGeometry(const vec3p* positions, const uint16_t* jointsAndWeights, size_t influencesPerVertex, size_t vertexCount) = 0;

	protected:
		virtual ~Skin() {}
	};

	//everything is copied. The matrices are stored by column as in glTF, nullptr: identity. nullptr and a logged error when a joint has no bone
	ANIMATION_MODULE_INTERFACE Skin* createSkin(Skeleton* skeleton, const uint32_t* jointBones, const mat4p* inverseBindMatrices, size_t jointCount);
}
