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
			combineToRanges();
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

	void InstanceChangeTracker::combineToRanges()
	{
		assert(!m_changedObjects.empty());
		auto getGapBefore = [this](size_t i) { return m_instanceOffsets[m_changedObjects[i]] - m_instanceOffsets[m_changedObjects[i - 1] + 1]; };

		m_rangeEnds.clear();
		for (size_t i = 1; i < m_changedObjects.size(); ++i)
		{
			if (getGapBefore(i) > MAX_WRITTEN_GAP)
			{
				m_rangeEnds.push_back(i);
			}
		}
		if (m_rangeEnds.size() >= MAX_RANGES)
		{
			//only the largest gaps are left out
			std::nth_element(m_rangeEnds.begin(), m_rangeEnds.begin() + MAX_RANGES - 1, m_rangeEnds.end(), [&](size_t a, size_t b) { return getGapBefore(a) > getGapBefore(b); });
			m_rangeEnds.resize(MAX_RANGES - 1);
			std::sort(m_rangeEnds.begin(), m_rangeEnds.end());
		}
		m_rangeEnds.push_back(m_changedObjects.size());

		size_t begin = 0;
		for (size_t end : m_rangeEnds)
		{
			const size_t firstObject = m_changedObjects[begin];
			m_changedRanges.push_back({ firstObject, m_changedObjects[end - 1] + 1 - firstObject });
			begin = end;
		}
	}
}
