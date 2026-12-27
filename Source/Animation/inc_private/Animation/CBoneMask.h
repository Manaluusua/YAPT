#pragma once

#include <Animation/BoneMask.h>
#include <Animation/CSkeleton.h>
#include <Common/RCObjectPtr.h>
#include <vector>

namespace YAPT
{
	class CBoneMask final : public BoneMask
	{
	public:
		CBoneMask(CSkeleton* skeleton, std::vector<float>&& weights);

		virtual Skeleton* getSkeleton() const final { return m_skeleton.get(); }
		virtual float getWeight(size_t bone) const final;

		const CSkeleton& getSkeletonInternal() const { return *m_skeleton; }
		const float* getWeights() const { return m_weights.data(); }

	protected:
		virtual ~CBoneMask() {}

	private:
		RCObjectPtr<CSkeleton> m_skeleton;
		std::vector<float> m_weights;
	};
}
