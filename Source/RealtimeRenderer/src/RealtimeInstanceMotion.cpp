#include <RealtimeRenderer/RealtimeInstanceMotion.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneInstanceData.h>
#include <Common/Profiler.h>
#include <realtime/motionTypes.h>
#include <algorithm>

namespace YAPT
{
	static_assert(sizeof(ObjectMotionGPU) == 64, "ObjectMotionGPU must match the HLSL layout");

	RealtimeInstanceMotion::RealtimeInstanceMotion()
		:m_renderer(nullptr),
		m_layoutVersion(UINT64_MAX),
		m_statistics{},
		m_wordBuffer(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_recordBuffer(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false)
	{

	}

	void RealtimeInstanceMotion::init(CRenderer* rend)
	{
		m_renderer = rend;
		m_wordBuffer.init(rend->getGfxHandle());
		m_recordBuffer.init(rend->getGfxHandle());
	}

	void RealtimeInstanceMotion::shutdown()
	{
		m_wordBuffer.free();
		m_recordBuffer.free();
	}

	void RealtimeInstanceMotion::beginFrame()
	{
		std::swap(m_objects, m_lastObjects);
		m_objects.clear();
		m_records.clear();
		m_statistics = {};
	}

	uint32_t RealtimeInstanceMotion::getWordWithoutMotion(size_t dataIndex) const
	{
		return m_renderer->getRenderObjectManager().getAllPoses()[dataIndex].hasSlot() ? MOTION_DEFORMS : 0u;
	}

	void RealtimeInstanceMotion::addMovedObject(size_t dataIndex, const mat4& previousObjToWorld, const mat4& objToWorld, int32_t meshEntryDelta)
	{
		const mat4 previousMinusCurrentT = glm::transpose(previousObjToWorld - objToWorld);
		m_records.push_back({ { previousMinusCurrentT[0], previousMinusCurrentT[1], previousMinusCurrentT[2] }, meshEntryDelta });
		assert(m_records.size() <= MOTION_RECORD_MASK);
		const uint32_t deforms = meshEntryDelta != 0 ? MOTION_DEFORMS : getWordWithoutMotion(dataIndex);
		m_objects.push_back({ dataIndex, (uint32_t)m_records.size() | deforms });
	}

	void RealtimeInstanceMotion::addObjectWithoutPrevious(size_t dataIndex)
	{
		m_objects.push_back({ dataIndex, MOTION_NO_PREVIOUS });
		++m_statistics.objectsWithoutPrevious;
	}

	void RealtimeInstanceMotion::upload(const SceneInstanceData& instanceData, bool hasHistory)
	{
		YAPT_PROFILE_FUNCTION();
		std::sort(m_objects.begin(), m_objects.end(), [](const ObjectWord& a, const ObjectWord& b) { return a.dataIndex < b.dataIndex; });
		m_statistics.movedObjects = m_records.size();
		uploadRecords();

		//data indices and instances only move with the layout
		m_changedRanges.clear();
		const uint64_t layoutVersion = m_renderer->getRenderObjectManager().getLayoutVersion();
		if (layoutVersion != m_layoutVersion || !hasHistory)
		{
			m_layoutVersion = layoutVersion;
			writeAllWords(instanceData);
		}
		else
		{
			findChangedWords();
			if (!m_changedObjects.empty())
			{
				instanceData.getChangeTracker().combineToRanges(m_changedObjects, m_changedRanges);
			}
		}

		for (const InstanceChangeTracker::Range& range : m_changedRanges)
		{
			uploadWords(range, instanceData);
		}
	}

	void RealtimeInstanceMotion::uploadRecords()
	{
		const size_t count = std::max(m_records.size(), size_t(1));
		if (m_recordBuffer.getAllocatedEntryCount() < count)
		{
			m_recordBuffer.allocate(std::max(count * 2, size_t(64)), "RealtimeObjectMotion");
		}
		if (!m_records.empty())
		{
			memcpy(m_recordBuffer.map(0, m_records.size()), m_records.data(), m_records.size() * sizeof(ObjectMotionGPU));
			m_recordBuffer.unmap();
			m_statistics.uploadedBytes += m_records.size() * sizeof(ObjectMotionGPU);
		}
	}

	void RealtimeInstanceMotion::writeAllWords(const SceneInstanceData& instanceData)
	{
		const size_t capacity = m_wordBuffer.getAllocatedEntryCount();
		if (capacity == 0 || capacity < instanceData.getInstanceCount())
		{
			m_wordBuffer.allocate(std::max({ size_t(1), instanceData.getInstanceCount(), 2 * capacity }), "RealtimeInstanceMotion");
		}

		m_objectWords.resize(m_renderer->getRenderObjectManager().getNumberOfObjects());
		for (size_t i = 0; i < m_objectWords.size(); ++i)
		{
			m_objectWords[i] = getWordWithoutMotion(i);
		}
		for (const ObjectWord& object : m_objects)
		{
			m_objectWords[object.dataIndex] = object.word;
		}
		if (!m_objectWords.empty())
		{
			m_changedRanges.push_back({ 0, m_objectWords.size() });
		}
	}

	//goes through this frame's and the last frame's objects in order. An object that moves on usually keeps its word
	void RealtimeInstanceMotion::findChangedWords()
	{
		m_changedObjects.clear();
		const ObjectWord* last = m_lastObjects.begin();
		for (const ObjectWord& object : m_objects)
		{
			for (; last != m_lastObjects.end() && last->dataIndex < object.dataIndex; ++last)
			{
				setWord(last->dataIndex, getWordWithoutMotion(last->dataIndex));
			}
			if (last != m_lastObjects.end() && last->dataIndex == object.dataIndex)
			{
				++last;
			}
			setWord(object.dataIndex, object.word);
		}
		for (; last != m_lastObjects.end(); ++last)
		{
			setWord(last->dataIndex, getWordWithoutMotion(last->dataIndex));
		}
	}

	void RealtimeInstanceMotion::setWord(size_t dataIndex, uint32_t word)
	{
		if (m_objectWords[dataIndex] != word)
		{
			m_objectWords[dataIndex] = word;
			m_changedObjects.push_back(dataIndex);
		}
	}

	void RealtimeInstanceMotion::uploadWords(const InstanceChangeTracker::Range& objects, const SceneInstanceData& instanceData)
	{
		const size_t endObject = objects.firstObject + objects.objectCount;
		const size_t firstInstance = instanceData.getInstanceOffset(objects.firstObject);
		const size_t instanceCount = instanceData.getInstanceOffset(endObject) - firstInstance;
		if (instanceCount == 0) return;

		uint32_t* dst = reinterpret_cast<uint32_t*>(m_wordBuffer.map(firstInstance, instanceCount));
		for (size_t i = objects.firstObject; i < endObject; ++i)
		{
			const size_t submeshCount = instanceData.getInstanceOffset(i + 1) - instanceData.getInstanceOffset(i);
			dst = std::fill_n(dst, submeshCount, m_objectWords[i]);
		}
		m_wordBuffer.unmap();
		m_statistics.writtenWords += instanceCount;
		m_statistics.uploadedBytes += instanceCount * sizeof(uint32_t);
	}
}
