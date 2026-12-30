#pragma once

#include <Renderer/CommonDefines.h>
#include <Common/Vector.h>
#include <stdint.h>

namespace YAPT
{
	class CRenderer;

	//for a consumer that keeps something per instance (render object * submesh): where the instances of every render object are,
	//and which of them have changed since the consumer's last update
	class InstanceChangeTracker
	{
	public:
		//consecutive render objects
		struct Range
		{
			size_t firstObject; //data index
			size_t objectCount;
		};

		static constexpr size_t MAX_RANGES = 64;

		RENDERER_MODULE_INTERFACE InstanceChangeTracker();
		RENDERER_MODULE_INTERFACE ~InstanceChangeTracker();

		RENDERER_MODULE_INTERFACE bool isOutdated(CRenderer& renderer) const;
		//everything: the consumer needs all instances, no matter what changed
		RENDERER_MODULE_INTERFACE void update(CRenderer& renderer, bool everything);

		//sortedObjects: data indices, not empty. Appends at most MAX_RANGES ranges that contain them, unchanged objects in small gaps are included
		RENDERER_MODULE_INTERFACE void combineToRanges(const Vector<size_t>& sortedObjects, Vector<Range>& ranges) const;

		//of the last update, see combineToRanges
		const Vector<Range>& getChangedRanges() const { return m_changedRanges; }
		size_t getInstanceCount() const { return m_instanceOffsets.empty() ? 0 : m_instanceOffsets.back(); }
		//up to and including the number of render objects
		size_t getInstanceOffset(size_t renderObjectDataIndex) const { return m_instanceOffsets[renderObjectDataIndex]; }

	private:
		void updateInstanceOffsets(CRenderer& renderer);
		void findChangedObjects(CRenderer& renderer, uint64_t lastVersion);

		uint64_t m_version;
		uint64_t m_layoutVersion;
		Vector<size_t> m_instanceOffsets;
		Vector<size_t> m_changedObjects; //data indices in order
		Vector<Range> m_changedRanges;
	};
}
