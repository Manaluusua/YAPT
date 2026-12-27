#include <Animation/CBoneMask.h>
#include <Common/Logger.h>
#include <assert.h>
#include <utility>

namespace YAPT
{
	BoneMask* createBoneMask(Skeleton* skeletonInterface, const char* const* boneNames, const float* weights, size_t count)
	{
		CSkeleton* skeleton = static_cast<CSkeleton*>(skeletonInterface);
		constexpr float INHERITED = -1.f;
		std::vector<float> boneWeights(skeleton->getBoneCount(), INHERITED);
		for (size_t i = 0; i < count; ++i)
		{
			const uint32_t bone = skeleton->findBone(boneNames[i]);
			if (bone == INVALID_BONE)
			{
				YAPT_LOG_ERROR("Skeleton %s has no bone %s for a mask", skeleton->getName(), boneNames[i]);
				return nullptr;
			}
			boneWeights[bone] = weights != nullptr ? glm::clamp(weights[i], 0.f, 1.f) : 1.f;
		}
		//parents come first
		for (size_t i = 0; i < boneWeights.size(); ++i)
		{
			if (boneWeights[i] != INHERITED) continue;
			const uint32_t parent = skeleton->getParents()[i];
			boneWeights[i] = parent != INVALID_BONE ? boneWeights[parent] : 0.f;
		}
		return new CBoneMask(skeleton, std::move(boneWeights));
	}

	CBoneMask::CBoneMask(CSkeleton* skeleton, std::vector<float>&& weights)
		:m_skeleton(skeleton),
		m_weights(std::move(weights))
	{
	}

	float CBoneMask::getWeight(size_t bone) const
	{
		assert(bone < m_weights.size());
		return m_weights[bone];
	}
}
