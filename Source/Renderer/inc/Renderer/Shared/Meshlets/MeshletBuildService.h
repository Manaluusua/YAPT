#pragma once

#include <Renderer/Meshlet.h>
#include <Renderer/Mesh.h>
#include <Renderer/Buffer.h>
#include <Renderer/Shared/Meshlets/MeshletBuilder.h>
#include <Common/RCObjectPtr.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace YAPT
{
	class RendererCache;

	class CMeshletBuildResult : public MeshletBuildResult
	{
	public:
		explicit CMeshletBuildResult(MeshletBuildData&& data) : m_data(std::move(data)) {}

		virtual const void* getIndices() const final { return m_data.indices.data(); }
		virtual size_t getIndexCount() const final { return m_data.indexCount; }
		virtual bool uses16BitIndices() const final { return m_data.use16BitIndices; }
		virtual const MeshletDefinition* getMeshlets() const final { return m_data.meshlets.data(); }
		virtual size_t getMeshletCount() const final { return m_data.meshlets.size(); }
		virtual vec3p getBoundsMin() const final { return m_data.boundsMin; }
		virtual vec3p getBoundsMax() const final { return m_data.boundsMax; }

	private:
		MeshletBuildData m_data;
	};

	// Runs fire-and-forget meshlet builds on its own threads; results are applied on the thread calling applyCompleted.
	class MeshletBuildService
	{
	public:
		MeshletBuildService(RendererCache& cache);
		~MeshletBuildService();

		void submit(const MeshletAsyncBuildRequest& request);

		// Uploads reordered indices and sets the submeshes of finished builds. Call on the thread that calls Renderer::render.
		void applyCompleted();

		bool hasPending() const { return m_pendingCount.load() > 0; }

		void shutdown();

	private:
		struct KeyHash
		{
			size_t operator()(const RendererCacheKey& k) const { return size_t(k.low ^ (k.high * 0x9E3779B97F4A7C15ull)); }
		};

		struct Job
		{
			RCObjectPtr<Mesh> mesh;
			RCObjectPtr<Buffer> indexBuffer;
			MeshletAsyncBuildRequest request;
			std::vector<uint8_t> ownedIndices;
			std::vector<uint8_t> ownedPositions;
			MeshletBuildData result;
			bool success = false;
		};

		void workerLoop();
		void process(Job& job);
		void finish(Job* job, bool apply);

		RendererCache& m_cache;

		std::vector<std::thread> m_workers;
		std::mutex m_mutex;
		std::condition_variable m_workAvailable;
		std::condition_variable m_keyReleased;
		std::deque<Job*> m_queue;
		std::vector<Job*> m_completed;
		std::unordered_set<RendererCacheKey, KeyHash> m_buildingKeys;
		std::atomic<uint32_t> m_pendingCount;
		bool m_shutDown;
	};
}
