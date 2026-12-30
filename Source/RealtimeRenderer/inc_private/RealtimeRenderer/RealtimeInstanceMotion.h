#pragma once

#include <Math/Math.h>
#include <Common/Vector.h>
#include <Renderer/Shared/InstanceChangeTracker.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>

namespace YAPT
{
	class CRenderer;
	class SceneInstanceData;

	//keep in sync with realtime/motion.hlsl
	struct ObjectMotionGPU
	{
		vec4p previousMinusCurrent[3]; //rows of the previous object to world matrix minus the current one
	};

	//tells realtime/motion.hlsl which render objects are not where they were in the previous frame: a word per instance (MOTION_*) and a
	//record per moved object
	class RealtimeInstanceMotion
	{
	public:

		struct Statistics
		{
			size_t movedObjects;
			size_t objectsWithoutPrevious;
			size_t writtenWords;
			size_t uploadedBytes;
		};

		RealtimeInstanceMotion();

		void init(CRenderer* rend);
		void shutdown();

		//in every frame: beginFrame, every object that changed at most once, then upload
		void beginFrame();
		void addMovedObject(size_t dataIndex, const mat4& previousObjToWorld, const mat4& objToWorld);
		void addObjectWithoutPrevious(size_t dataIndex);
		//instanceData: of this frame. The buffers may be replaced
		void upload(const SceneInstanceData& instanceData);

		bool hasMotion() const { return !m_objects.empty(); }
		const Statistics& getStatistics() const { return m_statistics; }

		//both have at least one entry
		BufferViewHandle getInstanceWordsView() const { return m_wordBuffer.getBufferViewHandle(); }
		BufferViewHandle getObjectRecordsView() const { return m_recordBuffer.getBufferViewHandle(); }

	private:

		struct ObjectWord
		{
			size_t dataIndex;
			uint32_t word;
		};

		void uploadRecords();
		void writeAllWords(const SceneInstanceData& instanceData);
		void findChangedWords();
		void setWord(size_t dataIndex, uint32_t word);
		void uploadWords(const InstanceChangeTracker::Range& objects, const SceneInstanceData& instanceData);

		CRenderer* m_renderer;
		uint64_t m_layoutVersion;

		Vector<ObjectWord> m_objects; //this frame's, the words of all others are 0
		Vector<ObjectWord> m_lastObjects;
		Vector<ObjectMotionGPU> m_records;
		Vector<uint32_t> m_objectWords; //per render object, what the buffer has for all of its instances
		Vector<size_t> m_changedObjects;
		Vector<InstanceChangeTracker::Range> m_changedRanges;
		Statistics m_statistics;

		DynamicSizeGpuBufferHelper<uint32_t> m_wordBuffer;
		DynamicSizeGpuBufferHelper<ObjectMotionGPU> m_recordBuffer;
	};
}
