#pragma once

#include <Animation/CSkeleton.h>
#include <Animation/Skin.h>
#include <Common/RCObjectPtr.h>
#include <Math/AABB.h>
#include <vector>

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

		void setUsedByAnimator() { m_isUsedByAnimator = true; }

	protected:
		virtual ~CSkin() {}

	private:
		RCObjectPtr<CSkeleton> m_skeleton;
		std::vector<uint32_t> m_jointBones;
		std::vector<mat3x4p> m_inverseBindMatrices;
		std::vector<AABB> m_jointBounds;
		std::vector<JointBox> m_jointBoxes;
		bool m_isUsedByAnimator;
	};
}
