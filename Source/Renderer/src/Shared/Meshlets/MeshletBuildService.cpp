#include <Renderer/Shared/Meshlets/MeshletBuildService.h>
#include <Renderer/Shared/RendererCache.h>
#include <Common/Logger.h>
#include <Common/Profiler.h>
#include <algorithm>
#include <cstring>

namespace YAPT
{
	MeshletBuildService::MeshletBuildService(RendererCache& cache)
		:m_cache(cache),
		m_pendingCount(0),
		m_shutDown(false)
	{
		const unsigned int hw = std::max(2u, std::thread::hardware_concurrency());
		const unsigned int workerCount = std::min(4u, hw / 2);
		for (unsigned int i = 0; i < workerCount; ++i)
		{
			m_workers.emplace_back(&MeshletBuildService::workerLoop, this);
		}
	}

	MeshletBuildService::~MeshletBuildService()
	{
		shutdown();
	}

	void MeshletBuildService::submit(const MeshletAsyncBuildRequest& request)
	{
		assert(request.mesh && request.indexBuffer);

		Job* job = new Job;
		job->mesh = request.mesh;
		job->indexBuffer = request.indexBuffer;
		job->request = request;

		if (!request.releaseData)
		{
			const MeshletBuildInput& in = request.input;
			const size_t indexBytes = in.indexCount * (in.use16BitIndices ? 2 : 4);
			const size_t positionSize = in.positionFormat == ResourceFormat::RGBA32_SFLOAT ? 16 : 12;
			const size_t positionBytes = in.vertexCount > 0 ? (in.vertexCount - 1) * in.positionStrideInBytes + positionSize : 0;
			if (in.indices && indexBytes > 0)
			{
				job->ownedIndices.assign(static_cast<const uint8_t*>(in.indices), static_cast<const uint8_t*>(in.indices) + indexBytes);
			}
			if (in.positions && positionBytes > 0)
			{
				job->ownedPositions.assign(static_cast<const uint8_t*>(in.positions), static_cast<const uint8_t*>(in.positions) + positionBytes);
			}
			job->request.input.indices = job->ownedIndices.empty() ? nullptr : job->ownedIndices.data();
			job->request.input.positions = job->ownedPositions.empty() ? nullptr : job->ownedPositions.data();
		}

		m_pendingCount.fetch_add(1);
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_shutDown)
			{
				m_completed.push_back(job);
				return;
			}
			m_queue.push_back(job);
		}
		m_workAvailable.notify_one();
	}

	void MeshletBuildService::workerLoop()
	{
		YAPT_PROFILE_SET_THREAD_NAME("Meshlet builder");
		while (true)
		{
			Job* job = nullptr;
			{
				std::unique_lock<std::mutex> lock(m_mutex);
				m_workAvailable.wait(lock, [this] { return m_shutDown || !m_queue.empty(); });
				if (m_shutDown)
				{
					return;
				}
				job = m_queue.front();
				m_queue.pop_front();
			}

			process(*job);

			std::lock_guard<std::mutex> lock(m_mutex);
			m_completed.push_back(job);
		}
	}

	void MeshletBuildService::process(Job& job)
	{
		YAPT_PROFILE_FUNCTION();
		const MeshletBuildInput& input = job.request.input;
		if (!MeshletBuilder::validateInput(input))
		{
			job.success = false;
			return;
		}

		const RendererCacheKey key = MeshletBuilder::computeKey(input);

		// identical submeshes in flight are built once, the others then hit the cache
		{
			std::unique_lock<std::mutex> lock(m_mutex);
			m_keyReleased.wait(lock, [this, &key] { return m_shutDown || m_buildingKeys.find(key) == m_buildingKeys.end(); });
			if (m_shutDown)
			{
				job.success = false;
				return;
			}
			m_buildingKeys.insert(key);
		}

		job.success = MeshletBuilder::buildCached(m_cache, input, key, job.result);

		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_buildingKeys.erase(key);
		}
		m_keyReleased.notify_all();
	}

	void MeshletBuildService::finish(Job* job, bool apply)
	{
		const MeshletAsyncBuildRequest& req = job->request;
		if (apply)
		{
			SubmeshDefinition def;
			def.indexOffset = req.indexOffset;
			def.indexCount = req.input.indexCount;
			def.vertexOffset = req.vertexOffset;

			if (job->success)
			{
				const MeshletBuildData& r = job->result;
				if (!r.indices.empty())
				{
					job->indexBuffer->upload(req.indexBufferOffsetInBytes, r.indices.size(), r.indices.data());
				}
				def.bounds = AABB(vec3(r.boundsMin), vec3(r.boundsMax));
				def.meshlets = r.meshlets.data();
				def.meshletCount = r.meshlets.size();
			}
			else
			{
				YAPT_LOG_WARNING("Meshlet build failed for submesh %zu, using a single meshlet", req.submeshIndex);
				vec3p bmin, bmax;
				MeshletBuilder::computeBounds(req.input, bmin, bmax);
				def.bounds = AABB(vec3(bmin), vec3(bmax));
			}
			job->mesh->setSubmesh(req.submeshIndex, def);
		}

		if (req.releaseData)
		{
			req.releaseData(req.userData);
		}
		delete job;
		m_pendingCount.fetch_sub(1);
	}

	void MeshletBuildService::applyCompleted()
	{
		std::vector<Job*> completed;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			completed.swap(m_completed);
		}
		for (Job* job : completed)
		{
			finish(job, true);
		}
	}

	void MeshletBuildService::shutdown()
	{
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_shutDown && m_workers.empty())
			{
				return;
			}
			m_shutDown = true;
		}
		m_workAvailable.notify_all();
		m_keyReleased.notify_all();
		for (std::thread& t : m_workers)
		{
			t.join();
		}
		m_workers.clear();

		std::vector<Job*> remaining;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			remaining.assign(m_queue.begin(), m_queue.end());
			m_queue.clear();
			remaining.insert(remaining.end(), m_completed.begin(), m_completed.end());
			m_completed.clear();
		}
		for (Job* job : remaining)
		{
			finish(job, false);
		}
	}
}
