#pragma once

#include <Common/RCObject.h>
#include <Math/Math.h>
#include <Math/AABB.h>

namespace YAPT
{
	class Mesh;

	/**
		One pose of one or more skinned meshes that share their joint matrices. The renderer skins the meshes once per pose, everything that
		shows the slot reads that result. A new slot shows the undeformed meshes.
	*/
	class PoseSlot : public RCObject
	{
	public:
		virtual size_t getMeshCount() const = 0;
		virtual Mesh* getMesh(size_t index) const = 0;
		virtual size_t getJointCount() const = 0;

		//the matrices are copied, jointCount has to be the slot's. The bounds are in object space and have to contain the deformed meshes.
		//Any thread between two render calls, one thread per slot. The last call before render counts
		virtual void setPose(const mat3x4p* jointMatrices, size_t jointCount, const AABB& bounds) = 0;

	protected:
		virtual ~PoseSlot() {}
	};
}
