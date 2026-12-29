#pragma once

#include <Animation/BoneMask.h>
#include <Animation/CSkeleton.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>

namespace YAPT
{
	class CBoneMask final : public BoneMask
	{
	public:
		CBoneMask(CSkeleton* skeleton, Vector<float>&& weights);

		virtual Skeleton* getSkeleton() const final { return m_skeleton.get(); }
		virtual float getWeight(size_t bone) const final;

		const CSkeleton& getSkeletonInternal() const { return *m_skeleton; }
		const float* getWeights() const { return m_weights.data(); }

	protected:
		virtual ~CBoneMask() {}

	private:
		RCObjectPtr<CSkeleton> m_skeleton;
		Vector<float> m_weights;
	};
}
