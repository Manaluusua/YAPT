#pragma once

#include <Animation/CSkeleton.h>
#include <Animation/Skin.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>
#include <Math/AABB.h>

namespace YAPT
{
	class CSkin final : public Skin
	{
	public:
		//around the vertices that a joint moves, in the space of the mesh. Negative extents without any
		struct JointBox
		{
			vec3p center;
			vec3p extents;
		};

		CSkin(CSkeleton* skeleton, const uint32_t* jointBones, const mat4p* inverseBindMatrices, size_t jointCount);

		virtual Skeleton* getSkeleton() const final { return m_skeleton.get(); }
		virtual size_t getJointCount() const final { return m_jointBones.size(); }
		virtual uint32_t getJointBone(size_t joint) const final;
		virtual void addGeometry(const vec3p* positions, const uint16_t* jointsAndWeights, size_t influencesPerVertex, size_t vertexCount) final;

		const uint32_t* getJointBones() const { return m_jointBones.data(); }
		const mat3x4p* getInverseBindMatrices() const { return m_inverseBindMatrices.data(); }
		const JointBox* getJointBoxes() const { return m_jointBoxes.data(); }
		size_t getVertexCount() const { return m_vertexCount; }

		void setUsedByAnimator() { m_isUsedByAnimator = true; }

	protected:
		virtual ~CSkin() {}

	private:
		RCObjectPtr<CSkeleton> m_skeleton;
		Vector<uint32_t> m_jointBones;
		Vector<mat3x4p> m_inverseBindMatrices;
		Vector<AABB> m_jointBounds;
		Vector<JointBox> m_jointBoxes;
		size_t m_vertexCount;
		bool m_isUsedByAnimator;
	};
}
