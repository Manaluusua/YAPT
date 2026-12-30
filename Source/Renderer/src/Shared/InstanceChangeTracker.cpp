#include <Renderer/Shared/InstanceChangeTracker.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Common/Profiler.h>
#include <algorithm>

namespace YAPT
{
	//in instances: writing unchanged ones costs less than another upload
	static constexpr size_t MAX_WRITTEN_GAP = 16;

	InstanceChangeTracker::InstanceChangeTracker()
		:m_version(0),
		m_layoutVersion(UINT64_MAX)
	{
	}

	InstanceChangeTracker::~InstanceChangeTracker()
	{
	}

	bool InstanceChangeTracker::isOutdated(CRenderer& renderer) const
	{
		return renderer.getRenderObjectManager().getVersion() != m_version;
	}

	void InstanceChangeTracker::update(CRenderer& renderer, bool everything)
	{
		YAPT_PROFILE_FUNCTION();
		RenderObjectManager& objects = renderer.getRenderObjectManager();
		const uint64_t lastVersion = m_version;
		m_version = objects.getVersion();
		m_changedRanges.clear();

		if (objects.getLayoutVersion() != m_layoutVersion)
		{
			m_layoutVersion = objects.getLayoutVersion();
			updateInstanceOffsets(renderer);
			everything = true;
		}

		if (everything)
		{
			if (objects.getNumberOfObjects() > 0)
			{
				m_changedRanges.push_back({ 0, objects.getNumberOfObjects() });
			}
		}
		else if (m_version != lastVersion)
		{
			findChangedObjects(renderer, lastVersion);
			combineToRanges(m_changedObjects, m_changedRanges);
		}
	}

	void InstanceChangeTracker::updateInstanceOffsets(CRenderer& renderer)
	{
		MeshManager& meshes = renderer.getMeshManager();
		const MeshIndex* meshPerObject = renderer.getRenderObjectManager().getAllMeshes();
		const size_t objectCount = renderer.getRenderObjectManager().getNumberOfObjects();

		m_instanceOffsets.resize(objectCount + 1);
		size_t instanceCount = 0;
		for (size_t i = 0; i < objectCount; ++i)
		{
			m_instanceOffsets[i] = instanceCount;
			instanceCount += meshes.getMeshInternal(meshPerObject[i])->getSubmeshCount();
		}
		m_instanceOffsets[objectCount] = instanceCount;
	}

	//without created ones, those change the layout
	void InstanceChangeTracker::findChangedObjects(CRenderer& renderer, uint64_t lastVersion)
	{
		RenderObjectManager& objects = renderer.getRenderObjectManager();
		m_changedObjects.clear();
		if (objects.getDeltaBaseVersion() == lastVersion)
		{
			const RenderObjectId* ids;
			size_t count;
			objects.getModifiedEntries(ids, count);
			for (size_t i = 0; i < count; ++i)
			{
				m_changedObjects.push_back(objects.getDataIndexForRenderObjectId(ids[i]));
			}
			std::sort(m_changedObjects.begin(), m_changedObjects.end());
			return;
		}

		const uint64_t* changeVersions = objects.getAllChangeVersions();
		const size_t objectCount = objects.getNumberOfObjects();
		for (size_t i = 0; i < objectCount; ++i)
		{
			if (changeVersions[i] > lastVersion)
			{
				m_changedObjects.push_back(i);
			}
		}
	}

	void InstanceChangeTracker::combineToRanges(const Vector<size_t>& sortedObjects, Vector<Range>& ranges) const
	{
		assert(!sortedObjects.empty());
		auto getGapBefore = [&](size_t i) { return m_instanceOffsets[sortedObjects[i]] - m_instanceOffsets[sortedObjects[i - 1] + 1]; };

		Vector<size_t, MAX_RANGES> rangeEnds; //in sortedObjects
		for (size_t i = 1; i < sortedObjects.size(); ++i)
		{
			if (getGapBefore(i) > MAX_WRITTEN_GAP)
			{
				rangeEnds.push_back(i);
			}
		}
		if (rangeEnds.size() >= MAX_RANGES)
		{
			//only the largest gaps are left out
			std::nth_element(rangeEnds.begin(), rangeEnds.begin() + MAX_RANGES - 1, rangeEnds.end(), [&](size_t a, size_t b) { return getGapBefore(a) > getGapBefore(b); });
			rangeEnds.resize(MAX_RANGES - 1);
			std::sort(rangeEnds.begin(), rangeEnds.end());
		}
		rangeEnds.push_back(sortedObjects.size());

		size_t begin = 0;
		for (size_t end : rangeEnds)
		{
			const size_t firstObject = sortedObjects[begin];
			ranges.push_back({ firstObject, sortedObjects[end - 1] + 1 - firstObject });
			begin = end;
		}
	}
}
