#pragma once

#include <Animation/Skeleton.h>
#include <Common/Vector.h>
#include <string>

namespace YAPT
{
	class CSkeleton final : public Skeleton
	{
	public:
		CSkeleton(const char* name, const BoneDefinition* bones, size_t boneCount);

		virtual const char* getName() const final { return m_name.c_str(); }
		virtual size_t getBoneCount() const final { return m_parents.size(); }
		virtual const char* getBoneName(size_t bone) const final;
		virtual uint32_t getParent(size_t bone) const final;
		virtual const BoneTransform& getRestTransform(size_t bone) const final;
		virtual uint32_t findBone(const char* name) const final;

		const uint32_t* getParents() const { return m_parents.data(); }
		const BoneTransform* getRestPose() const { return m_restPose.data(); }

		//same names, hierarchy and rest pose: a clip for one fits the other as it is
		bool isEqual(const CSkeleton& other) const;

	protected:
		virtual ~CSkeleton() {}

	private:
		std::string m_name;
		Vector<std::string> m_boneNames;
		Vector<uint32_t> m_parents;
		Vector<BoneTransform> m_restPose;
	};
}
