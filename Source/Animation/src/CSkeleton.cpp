#include <Animation/CSkeleton.h>
#include <Common/Logger.h>
#include <assert.h>

namespace YAPT
{
	namespace
	{
		bool areClose(const vec3p& a, const vec3p& b)
		{
			return glm::length(a - b) <= 1e-4f * glm::max(glm::length(a), glm::length(b)) + 1e-6f;
		}

		bool areClose(const quatp& a, const quatp& b)
		{
			return glm::abs(glm::dot(a, b)) >= 1.f - 1e-6f;
		}
	}

	Skeleton* createSkeleton(const char* name, const BoneDefinition* bones, size_t boneCount)
	{
		if (boneCount == 0)
		{
			YAPT_LOG_ERROR("Skeleton %s has no bones", name);
			return nullptr;
		}
		for (size_t i = 0; i < boneCount; ++i)
		{
			if (bones[i].parent != INVALID_BONE && bones[i].parent >= i)
			{
				YAPT_LOG_ERROR("Skeleton %s: the parent of bone %s does not come before it", name, bones[i].name);
				return nullptr;
			}
		}
		return new CSkeleton(name, bones, boneCount);
	}

	CSkeleton::CSkeleton(const char* name, const BoneDefinition* bones, size_t boneCount)
		:m_name(name)
	{
		m_boneNames.reserve(boneCount);
		m_parents.reserve(boneCount);
		m_restPose.reserve(boneCount);
		for (size_t i = 0; i < boneCount; ++i)
		{
			m_boneNames.push_back(bones[i].name);
			m_parents.push_back(bones[i].parent);
			m_restPose.push_back(bones[i].rest);
			m_restPose.back().rotation = glm::normalize(bones[i].rest.rotation);
		}
	}

	const char* CSkeleton::getBoneName(size_t bone) const
	{
		assert(bone < m_boneNames.size());
		return m_boneNames[bone].c_str();
	}

	uint32_t CSkeleton::getParent(size_t bone) const
	{
		assert(bone < m_parents.size());
		return m_parents[bone];
	}

	const BoneTransform& CSkeleton::getRestTransform(size_t bone) const
	{
		assert(bone < m_restPose.size());
		return m_restPose[bone];
	}

	uint32_t CSkeleton::findBone(const char* name) const
	{
		for (size_t i = 0; i < m_boneNames.size(); ++i)
		{
			if (m_boneNames[i] == name) return uint32_t(i);
		}
		return INVALID_BONE;
	}

	bool CSkeleton::isEqual(const CSkeleton& other) const
	{
		if (this == &other) return true;
		if (m_parents.size() != other.m_parents.size()) return false;

		for (size_t i = 0; i < m_restPose.size(); ++i)
		{
			if (m_parents[i] != other.m_parents[i] || m_boneNames[i] != other.m_boneNames[i]) return false;
			const BoneTransform& a = m_restPose[i];
			const BoneTransform& b = other.m_restPose[i];
			if (!areClose(a.rotation, b.rotation) || !areClose(a.translation, b.translation) || !areClose(a.scale, b.scale)) return false;
		}
		return true;
	}
}
