#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Math/MathUtility.h>
#include <cullingTypes.h>

namespace YAPT
{
	RealtimeSceneResources::RealtimeSceneResources()
		:m_renderer(nullptr),
		m_matMngr(nullptr),
		m_meshMngr(nullptr),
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
		m_pyramidMipVar = m_renderer->getConcreteRendererConfiguration().getIntVariable(RVARNAME_CULLING_PYRAMID_MIP);

		m_instanceData.init(rend, matMngr, meshMngr);
		m_viewConstants.init(pipelineLifetimeResources, "RealtimeViewConstants");
		m_instanceCount = 0;
		m_meshletCount = 0;
		m_meshletChunkCount = 0;
		m_firstUpdate = true;
	}

	void RealtimeSceneResources::shutdown()
	{
		m_instanceData.shutdown();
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
			rebuildInstances();
			m_firstUpdate = false;
		}

		RealtimeViewConstants* constants = m_viewConstants.getData();
		constants->worldToClip = m_renderer->getCurrentRenderView().getViewProjectionPlatform();
		constants->renderResolution = vec4p((float)renderResolution.x, (float)renderResolution.y, 1.f / (float)renderResolution.x, 1.f / (float)renderResolution.y);
		constants->debugView = uvec4p(uint32_t(m_debugView), uint32_t(m_pyramidMipVar.get()), 0, 0);
		const vec2& nearFar = m_renderer->getCurrentRenderView().getNearFar();
		constants->nearFar = vec4p(nearFar.x, nearFar.y, 0.f, 0.f);
		m_viewConstants.flush();
	}

	void RealtimeSceneResources::rebuildInstances()
	{
		m_instanceOffsetPerRenderObject.resize(m_renderer->getRenderObjectManager().getNumberOfObjects());
		size_t instanceCount = SceneInstanceData::computeInstanceOffsets(m_renderer, m_instanceOffsetPerRenderObject.data());
		SceneInstanceData::SceneData sceneData = SceneInstanceData::gatherSceneData(m_renderer, m_instanceOffsetPerRenderObject.data(), instanceCount);
		m_instanceData.update(sceneData);
		m_instanceCount = (uint32_t)instanceCount;

		MeshManager& meshMngr = m_renderer->getMeshManager();
		m_meshletCount = 0;
		m_meshletChunkCount = 0;
		for (size_t i = 0; i < sceneData.objectCount; ++i)
		{
			MeshInternal* mesh = meshMngr.getMeshInternal(sceneData.meshes[i]);
			for (size_t k = 0; k < mesh->getSubmeshCount(); ++k)
			{
				uint32_t meshletCount = (uint32_t)mesh->getSubmeshMeshletCount(k);
				m_meshletCount += meshletCount;
				m_meshletChunkCount += (meshletCount + CULL_MESHLET_CHUNK_SIZE - 1) / CULL_MESHLET_CHUNK_SIZE;
			}
		}
	}
}
