#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Math/MathUtility.h>
#include <algorithm>
#include <cullingTypes.h>

namespace YAPT
{
	RealtimeSceneResources::RealtimeSceneResources()
		:m_renderer(nullptr),
		m_matMngr(nullptr),
		m_meshMngr(nullptr),
		m_drawInstanceIndices(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_VERTEX_BUFFER | RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_drawArgs(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_INDIRECT_ARGUMENT_BUFFER | RESOURCE_USAGE_STORAGE_BUFFER, true, false),
		m_drawCount(0),
		m_instanceCount(0),
		m_meshletCount(0),
		m_meshletChunkCount(0),
		m_debugView(0),
		m_firstUpdate(true)
	{

	}

	RealtimeSceneResources::~RealtimeSceneResources()
	{

	}

	void RealtimeSceneResources::init(CRenderer* rend, RenderResourcesPool* pipelineLifetimeResources, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr)
	{
		m_renderer = rend;
		m_matMngr = matMngr;
		m_meshMngr = meshMngr;
		m_debugViewVar = m_renderer->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_VIEW);

		m_instanceData.init(rend, matMngr, meshMngr);
		m_viewConstants.init(pipelineLifetimeResources, "RealtimeViewConstants");
		m_drawInstanceIndices.init(rend->getGfxHandle());
		m_drawArgs.init(rend->getGfxHandle());

		m_drawBuckets.clear();
		m_drawCount = 0;
		m_instanceCount = 0;
		m_meshletCount = 0;
		m_meshletChunkCount = 0;
		m_firstUpdate = true;
	}

	void RealtimeSceneResources::shutdown()
	{
		m_instanceData.shutdown();
		m_drawInstanceIndices.free();
		m_drawArgs.free();
		m_drawBuckets.clear();
		m_drawCount = 0;
	}

	bool RealtimeSceneResources::hasSceneChanged()
	{
		uint64_t meshVersion = m_renderer->getMeshManager().getVersion();
		uint64_t materialVersion = m_renderer->getMaterialManager().getVersion();
		uint64_t renderObjectVersion = m_renderer->getRenderObjectManager().getVersion();
		bool changed = meshVersion != m_lastMeshVersion || materialVersion != m_lastMaterialVersion || renderObjectVersion != m_lastRenderObjectVersion;
		m_lastMeshVersion = meshVersion;
		m_lastMaterialVersion = materialVersion;
		m_lastRenderObjectVersion = renderObjectVersion;
		return changed;
	}

	void RealtimeSceneResources::update(uvec2 renderResolution)
	{
		m_debugView = (int32_t)m_debugViewVar.get();
		if (hasSceneChanged() || m_firstUpdate)
		{
			rebuildDraws();
			m_firstUpdate = false;
		}

		RealtimeViewConstants* constants = m_viewConstants.getData();
		constants->worldToClip = m_renderer->getCurrentRenderView().getViewProjectionPlatform();
		constants->renderResolution = vec4p((float)renderResolution.x, (float)renderResolution.y, 1.f / (float)renderResolution.x, 1.f / (float)renderResolution.y);
		constants->debugView = uvec4p(uint32_t(m_debugView), 0, 0, 0);
		m_viewConstants.flush();
	}

	void RealtimeSceneResources::rebuildDraws()
	{
		m_instanceOffsetPerRenderObject.resize(m_renderer->getRenderObjectManager().getNumberOfObjects());
		size_t instanceCount = SceneInstanceData::computeInstanceOffsets(m_renderer, m_instanceOffsetPerRenderObject.data());
		SceneInstanceData::SceneData sceneData = SceneInstanceData::gatherSceneData(m_renderer, m_instanceOffsetPerRenderObject.data(), instanceCount);
		m_instanceData.update(sceneData);
		m_instanceCount = (uint32_t)instanceCount;

		struct InstanceKey
		{
			uint64_t key;
			uint32_t instanceIndex;
			uint32_t indexCount;
		};

		std::vector<InstanceKey> keys;
		keys.reserve(instanceCount);

		MeshManager& meshMngr = m_renderer->getMeshManager();
		m_meshletCount = 0;
		m_meshletChunkCount = 0;
		for (size_t i = 0; i < sceneData.objectCount; ++i)
		{
			MeshInternal* mesh = meshMngr.getMeshInternal(sceneData.meshes[i]);
			for (size_t k = 0; k < mesh->getSubmeshCount(); ++k)
			{
				uint64_t meshEntry = m_meshMngr->getEntryIndexForMeshIdAndSubmesh(mesh->getID(), k);
				uint64_t matEntry = m_matMngr->getEntryIndexForMaterialId(sceneData.materials[i].getMaterialIDForSubmeshIndex(k));

				InstanceKey entry;
				entry.key = (meshEntry << 32) | (matEntry & 0xFFFFFFFF);
				entry.instanceIndex = (uint32_t)(m_instanceOffsetPerRenderObject[i] + k);
				entry.indexCount = (uint32_t)mesh->getSubmesh(k).indexCount;
				keys.push_back(entry);

				uint32_t meshletCount = (uint32_t)mesh->getSubmeshMeshletCount(k);
				m_meshletCount += meshletCount;
				m_meshletChunkCount += (meshletCount + CULL_MESHLET_CHUNK_SIZE - 1) / CULL_MESHLET_CHUNK_SIZE;
			}
		}

		std::sort(keys.begin(), keys.end(), [](const InstanceKey& a, const InstanceKey& b)
			{
				return a.key != b.key ? a.key < b.key : a.instanceIndex < b.instanceIndex;
			});

		std::vector<size_t> bucketFirstKey;
		m_drawBuckets.clear();
		for (size_t i = 0; i < keys.size(); ++i)
		{
			if (m_drawBuckets.empty() || keys[i].key != keys[i - 1].key)
			{
				DrawBucket bucket;
				bucket.meshEntryIndex = (uint32_t)(keys[i].key >> 32);
				bucket.materialEntryIndex = (uint32_t)(keys[i].key & 0xFFFFFFFF);
				bucket.firstInstance = (uint32_t)i;
				bucket.instanceCount = 0;
				m_drawBuckets.push_back(bucket);
				bucketFirstKey.push_back(i);
			}
			m_drawBuckets.back().instanceCount += 1;
		}

		std::vector<DrawIndirectArguments> args;
		for (size_t b = 0; b < m_drawBuckets.size(); ++b)
		{
			const DrawBucket& bucket = m_drawBuckets[b];
			DrawIndirectArguments arg;
			arg.vertexCount = keys[bucketFirstKey[b]].indexCount;
			arg.instanceCount = bucket.instanceCount;
			arg.firstVertex = 0;
			arg.firstInstance = bucket.firstInstance;
			args.push_back(arg);
		}
		m_drawCount = (uint32_t)args.size();

		size_t instanceEntries = max((size_t)1, keys.size());
		if (m_drawInstanceIndices.getAllocatedEntryCount() < instanceEntries)
		{
			m_drawInstanceIndices.allocate(instanceEntries, "RealtimeDrawInstanceIndices");
		}
		size_t argEntries = max((size_t)1, args.size());
		if (m_drawArgs.getAllocatedEntryCount() < argEntries)
		{
			m_drawArgs.allocate(argEntries, "RealtimeDrawArguments");
		}

		if (keys.empty()) return;

		char* instanceDst = m_drawInstanceIndices.map(0, keys.size());
		for (size_t i = 0; i < keys.size(); ++i)
		{
			memcpy(instanceDst + i * m_drawInstanceIndices.getAlignedEntrySize(), &keys[i].instanceIndex, sizeof(uint32_t));
		}
		m_drawInstanceIndices.unmap();

		char* argsDst = m_drawArgs.map(0, args.size());
		for (size_t i = 0; i < args.size(); ++i)
		{
			memcpy(argsDst + i * m_drawArgs.getAlignedEntrySize(), &args[i], sizeof(DrawIndirectArguments));
		}
		m_drawArgs.unmap();
	}
}
