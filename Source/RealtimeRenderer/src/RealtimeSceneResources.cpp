#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Math/MathUtility.h>
#include <cullingTypes.h>
#include <renderObjectFlags.h>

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
		m_debugPyramidMip(0),
		m_firstUpdate(true),
		m_shadowInvalidationBuffer(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false)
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
		m_shadowInvalidationBuffer.init(rend->getGfxHandle());
		m_instanceCount = 0;
		m_meshletCount = 0;
		m_meshletChunkCount = 0;
		m_firstUpdate = true;
	}

	void RealtimeSceneResources::shutdown()
	{
		m_instanceData.shutdown();
		m_shadowInvalidationBuffer.free();
		m_posedShadowCasters.clear();
		m_shadowCasters.clear();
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
		m_debugPyramidMip = m_pyramidMipVar.get();
		m_shadowInvalidations.clear();
		uint64_t poseVersion = m_renderer->getPoseSlotManager().getPoseVersion();
		if (hasSceneChanged() || m_firstUpdate)
		{
			rebuildInstances();
			diffShadowCasters();
			m_firstUpdate = false;
		}
		else if (poseVersion != m_lastPoseVersion)
		{
			diffPosedShadowCasters();
		}
		m_lastPoseVersion = poseVersion;

		const AABB* bounds = m_renderer->getRenderObjectManager().getAllBounds();
		for (size_t dataIndex : m_alwaysInvalidateCasters)
		{
			addShadowInvalidation(bounds[dataIndex]);
		}
		uploadShadowInvalidations();

		const RenderView& view = m_renderer->getCurrentRenderView();
		RealtimeViewConstants* constants = m_viewConstants.getData();
		constants->worldToClip = view.getViewProjectionRaster();
		constants->clipToWorld = glm::inverse(view.getViewProjectionRaster());
		constants->renderResolution = vec4p((float)renderResolution.x, (float)renderResolution.y, 1.f / (float)renderResolution.x, 1.f / (float)renderResolution.y);
		const vec2& nearFar = view.getNearFar();
		const mat4& projection = view.getProjection();
		constants->nearFar = vec4p(nearFar.x, nearFar.y, 0.5f * (float)renderResolution.x * glm::abs(projection[0][0]), 0.5f * (float)renderResolution.y * glm::abs(projection[1][1]));
		vec3 cameraPosition = vec3(glm::inverse(view.getView())[3]);
		constants->cameraPositionWS = vec4p(cameraPosition.x, cameraPosition.y, cameraPosition.z, 1.f);
		constants->worldToView = view.getView();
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

	void RealtimeSceneResources::addShadowInvalidation(const AABB& bounds)
	{
		m_shadowInvalidations.push_back({ vec4p(bounds.min, 0.f), vec4p(bounds.max, 0.f) });
	}

	//against the previous rebuild, so it does not matter how many frames passed in between: a changed caster invalidates where it was
	//and where it is now
	void RealtimeSceneResources::diffShadowCasters()
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const PoseSlotManager& slots = m_renderer->getPoseSlotManager();
		size_t count = objects.getNumberOfObjects();
		const RenderObjectId* ids = objects.getAllIds();
		const mat4* objToWorld = objects.getAllWorldMatrices();
		const MeshIndex* meshes = objects.getAllMeshes();
		const RenderObjectPose* poses = objects.getAllPoses();
		const AABB* bounds = objects.getAllBounds();
		const uint32_t* flags = objects.getAllFlags();

		++m_rebuildCount;
		m_alwaysInvalidateCasters.clear();
		m_posedShadowCasters.clear();
		for (size_t i = 0; i < count; ++i)
		{
			bool castShadow = (flags[i] & RENDEROBJECT_FLAG_CAST_SHADOW) != 0;
			uint64_t poseVersion = poses[i].hasSlot() ? slots.getPoseVersionForId(poses[i].slot) : 0;
			auto it = m_shadowCasters.find(ids[i]);
			if (it == m_shadowCasters.end())
			{
				if (castShadow)
				{
					addShadowInvalidation(bounds[i]);
				}
				it = m_shadowCasters.emplace(ids[i], ShadowCasterState{}).first;
			}
			else
			{
				const ShadowCasterState& previous = it->second;
				bool changed = previous.castShadow != castShadow || previous.mesh != meshes[i] || previous.objToWorld != objToWorld[i] ||
					previous.poseSlot != poses[i].slot || previous.poseVersion != poseVersion ||
					previous.bounds.min != bounds[i].min || previous.bounds.max != bounds[i].max;
				if (changed && previous.castShadow)
				{
					addShadowInvalidation(previous.bounds);
				}
				if (changed && castShadow)
				{
					addShadowInvalidation(bounds[i]);
				}
			}
			it->second = { objToWorld[i], meshes[i], poses[i].slot, poseVersion, bounds[i], castShadow, m_rebuildCount };
			if (castShadow && poses[i].hasSlot())
			{
				m_posedShadowCasters.push_back({ i, &it->second });
			}
			if (castShadow && (flags[i] & RENDEROBJECT_FLAG_SHADOW_ALWAYS_INVALIDATE) != 0)
			{
				m_alwaysInvalidateCasters.push_back(i);
			}
		}

		for (auto it = m_shadowCasters.begin(); it != m_shadowCasters.end();)
		{
			if (it->second.lastSeenRebuild != m_rebuildCount)
			{
				if (it->second.castShadow)
				{
					addShadowInvalidation(it->second.bounds);
				}
				it = m_shadowCasters.erase(it);
			}
			else
			{
				++it;
			}
		}
	}

	//when only poses changed. The parts of one character are neighbours with the same transform, they share a box
	void RealtimeSceneResources::diffPosedShadowCasters()
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const PoseSlotManager& slots = m_renderer->getPoseSlotManager();
		const RenderObjectPose* poses = objects.getAllPoses();
		const AABB* bounds = objects.getAllBounds();

		AABB box = AABB::createEmpty();
		const mat4* boxTransform = nullptr;
		for (const PosedShadowCaster& caster : m_posedShadowCasters)
		{
			uint64_t poseVersion = slots.getPoseVersionForId(poses[caster.dataIndex].slot);
			if (poseVersion == caster.state->poseVersion) continue;

			if (boxTransform != nullptr && *boxTransform != caster.state->objToWorld)
			{
				addShadowInvalidation(box);
				box = AABB::createEmpty();
			}
			boxTransform = &caster.state->objToWorld;
			box.encapsulate(caster.state->bounds);
			box.encapsulate(bounds[caster.dataIndex]);
			caster.state->bounds = bounds[caster.dataIndex];
			caster.state->poseVersion = poseVersion;
		}
		if (boxTransform != nullptr)
		{
			addShadowInvalidation(box);
		}
	}

	void RealtimeSceneResources::uploadShadowInvalidations()
	{
		size_t count = glm::max(m_shadowInvalidations.size(), size_t(1));
		if (m_shadowInvalidationBuffer.getAllocatedEntryCount() < count)
		{
			m_shadowInvalidationBuffer.allocate(glm::max(count * 2, size_t(64)), "RealtimeShadowInvalidations");
		}
		if (!m_shadowInvalidations.empty())
		{
			memcpy(m_shadowInvalidationBuffer.map(0, m_shadowInvalidations.size()), m_shadowInvalidations.data(), m_shadowInvalidations.size() * sizeof(ShadowInvalidationGPU));
			m_shadowInvalidationBuffer.unmap();
		}
	}
}
