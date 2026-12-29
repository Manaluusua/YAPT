#include <Animation/CSkin.h>
#include <Common/Logger.h>
#include <assert.h>

namespace YAPT
{
	Skin* createSkin(Skeleton* skeleton, const uint32_t* jointBones, const mat4p* inverseBindMatrices, size_t jointCount)
	{
		if (jointCount == 0)
		{
			YAPT_LOG_ERROR("A skin of skeleton %s has no joints", skeleton->getName());
			return nullptr;
		}
		for (size_t i = 0; i < jointCount; ++i)
		{
			if (jointBones[i] >= skeleton->getBoneCount())
			{
				YAPT_LOG_ERROR("Joint %zu of a skin of skeleton %s has no bone", i, skeleton->getName());
				return nullptr;
			}
		}
		return new CSkin(static_cast<CSkeleton*>(skeleton), jointBones, inverseBindMatrices, jointCount);
	}

	CSkin::CSkin(CSkeleton* skeleton, const uint32_t* jointBones, const mat4p* inverseBindMatrices, size_t jointCount)
		:m_skeleton(skeleton),
		m_inverseBindMatrices(jointCount),
		m_jointBounds(jointCount, AABB::createEmpty()),
		m_jointBoxes(jointCount, { vec3p(0.f), vec3p(-1.f) }),
		m_vertexCount(0),
		m_isUsedByAnimator(false)
	{
		m_jointBones.assign(jointBones, jointBones + jointCount);
		for (size_t i = 0; i < jointCount; ++i)
		{
			mat4p matrix = inverseBindMatrices ? inverseBindMatrices[i] : mat4p(1.f);
			for (int row = 0; row < 3; ++row)
			{
				m_inverseBindMatrices[i].rows[row] = vec4p(matrix[0][row], matrix[1][row], matrix[2][row], matrix[3][row]);
			}
		}
	}

	uint32_t CSkin::getJointBone(size_t joint) const
	{
		assert(joint < m_jointBones.size());
		return m_jointBones[joint];
	}

	void CSkin::addGeometry(const vec3p* positions, const uint16_t* jointsAndWeights, size_t influencesPerVertex, size_t vertexCount)
	{
		assert(influencesPerVertex == 4 || influencesPerVertex == 8);
		assert(!m_isUsedByAnimator);

		m_vertexCount += vertexCount;
		size_t invalidInfluences = 0;
		for (size_t i = 0; i < vertexCount; ++i)
		{
			vec3 position(positions[i]);
			for (size_t k = 0; k < influencesPerVertex; k += 4, jointsAndWeights += 8)
			{
				for (size_t j = 0; j < 4; ++j)
				{
					if (jointsAndWeights[4 + j] == 0) continue;

					size_t joint = jointsAndWeights[j];
					if (joint < m_jointBounds.size())
					{
						m_jointBounds[joint].encapsulate(position);
					}
					else
					{
						++invalidInfluences;
					}
				}
			}
		}
		if (invalidInfluences > 0)
		{
			YAPT_LOG_ERROR("%zu weights of a mesh refer to joints that its skin of skeleton %s doesn't have", invalidInfluences, m_skeleton->getName());
		}

		for (size_t i = 0; i < m_jointBounds.size(); ++i)
		{
			if (!m_jointBounds[i].isEmpty())
			{
				m_jointBoxes[i] = { vec3p(m_jointBounds[i].center()), vec3p(m_jointBounds[i].extents()) };
			}
		}
	}
}
