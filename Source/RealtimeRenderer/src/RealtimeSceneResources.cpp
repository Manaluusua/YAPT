#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <RealtimeRenderer/RealtimeVariables.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Common/Logger.h>
#include <Common/Profiler.h>
#include <Math/MathUtility.h>
#include <cullingTypes.h>
#include <renderObjectFlags.h>
#include <realtime/motionTypes.h>

namespace YAPT
{
	RealtimeSceneResources::RealtimeSceneResources()
		:m_renderer(nullptr),
		m_matMngr(nullptr),
		m_meshMngr(nullptr),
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
		m_logMotionStatsVar = m_renderer->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_REALTIME_DEBUG_MOTION_LOG_STATS);

		m_instanceData.init(rend, matMngr, meshMngr);
		m_instanceMotion.init(rend);
		m_viewConstants.init(pipelineLifetimeResources, "RealtimeViewConstants");
		m_shadowInvalidationBuffer.init(rend->getGfxHandle());
		m_meshletCount = 0;
		m_meshletChunkCount = 0;
		m_firstUpdate = true;
	}

	void RealtimeSceneResources::shutdown()
	{
		m_instanceData.shutdown();
		m_instanceMotion.shutdown();
		m_shadowInvalidationBuffer.free();
		m_posedShadowCasters.clear();
		m_objectStates.clear();
	}

	void RealtimeSceneResources::update(uvec2 renderResolution, bool keepsPixelSurfaces)
	{
		m_frameHistory.beginFrame(m_renderer->getFrameIndex(), renderResolution, m_renderer->getCurrentRenderView(), keepsPixelSurfaces);

		m_debugView = (int32_t)m_debugViewVar.get();
		m_debugPyramidMip = m_pyramidMipVar.get();
		m_instanceData.update();

		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		if (m_firstUpdate || m_renderer->getMeshManager().getVersion() != m_lastMeshVersion || objects.getLayoutVersion() != m_lastLayoutVersion)
		{
			countMeshlets();
		}
		m_shadowInvalidations.clear();
		m_replacedObjectBounds.clear();
		m_instanceMotion.beginFrame();
		updateObjectStates();
		uploadShadowInvalidations();
		m_instanceMotion.upload(m_instanceData, m_frameHistory.isValid());
		m_frameHistory.setSurfacesMoved(m_frameHistory.isValid() && (m_instanceMotion.hasMotion() || m_renderer->getSceneGpuData()->hasSkinningWork()));
		if (m_logMotionStatsVar.get() != 0)
		{
			logMotionStatistics();
		}

		m_firstUpdate = false;
		m_lastMeshVersion = m_renderer->getMeshManager().getVersion();
		m_lastLayoutVersion = objects.getLayoutVersion();
		m_lastRenderObjectVersion = objects.getVersion();
		m_lastPoseVersion = m_renderer->getPoseSlotManager().getPoseVersion();

		updateViewConstants(renderResolution);
	}

	void RealtimeSceneResources::updateViewConstants(uvec2 renderResolution)
	{
		const RealtimeFrameHistory::View& view = m_frameHistory.getView();
		const RealtimeFrameHistory::View& previousView = m_frameHistory.getPreviousView();
		RealtimeViewConstants* constants = m_viewConstants.getData();
		constants->worldToClip = view.worldToClip;
		constants->clipToWorld = glm::inverse(view.worldToClip);
		constants->renderResolution = vec4p((float)renderResolution.x, (float)renderResolution.y, 1.f / (float)renderResolution.x, 1.f / (float)renderResolution.y);
		constants->nearFar = view.nearFar;
		constants->cameraPositionWS = vec4p(view.cameraPosition, 1.f);
		constants->worldToView = m_renderer->getCurrentRenderView().getView();
		constants->prevWorldToClip = previousView.worldToClip;
		constants->clipToPrevClip = m_frameHistory.getClipToPreviousClip();
		constants->prevCameraPositionWS = vec4p(previousView.cameraPosition, 1.f);
		for (int i = 0; i < countOf(previousView.viewRays); ++i)
		{
			constants->viewRays[i] = vec4p(view.viewRays[i], 0.f);
			constants->prevViewRays[i] = vec4p(previousView.viewRays[i], 0.f);
		}
		constants->prevNearFar = previousView.nearFar;
		const uint32_t historyFlags = (m_frameHistory.isValid() ? REALTIME_HISTORY_VALID : 0u) | (m_frameHistory.haveSurfacesMoved() ? REALTIME_HISTORY_SURFACES_MOVED : 0u)
			| (m_frameHistory.hasPixelSurfaces() ? REALTIME_HISTORY_PIXEL_SURFACES : 0u);
		constants->history = uvec4p(historyFlags, (uint32_t)m_renderer->getFrameIndex(), 0u, 0u);
		m_viewConstants.flush();
	}

	void RealtimeSceneResources::countMeshlets()
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		MeshManager& meshMngr = m_renderer->getMeshManager();
		const MeshIndex* meshes = objects.getAllMeshes();
		const size_t objectCount = objects.getNumberOfObjects();
		m_meshletCount = 0;
		m_meshletChunkCount = 0;
		for (size_t i = 0; i < objectCount; ++i)
		{
			const MeshInternal* mesh = meshMngr.getMeshInternal(meshes[i]);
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

	void RealtimeSceneResources::updateObjectStates()
	{
		YAPT_PROFILE_FUNCTION();
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const uint64_t objectVersion = objects.getVersion();
		//a modified mesh changes the bounds of objects that are in none of the lists
		const bool meshesChanged = m_renderer->getMeshManager().getVersion() != m_lastMeshVersion;
		const bool missedChanges = objectVersion != m_lastRenderObjectVersion && objects.getDeltaBaseVersion() != m_lastRenderObjectVersion;
		m_objectStates.resize(objects.getHighestId() + 1);
		if (m_firstUpdate || meshesChanged || missedChanges)
		{
			compareAllObjects();
		}
		else if (objectVersion != m_lastRenderObjectVersion)
		{
			const RenderObjectId* ids;
			size_t count;
			objects.getDestroyedEntries(ids, count);
			for (size_t i = 0; i < count; ++i)
			{
				forgetObject(m_objectStates[ids[i]]);
			}
			objects.getCreatedEntries(ids, count);
			for (size_t i = 0; i < count; ++i)
			{
				compareObject(objects.getDataIndexForRenderObjectId(ids[i]));
			}
			objects.getModifiedEntries(ids, count);
			for (size_t i = 0; i < count; ++i)
			{
				compareObject(objects.getDataIndexForRenderObjectId(ids[i]));
			}
		}

		if (m_shadowCasterListsOutdated)
		{
			gatherShadowCasterLists();
		}
		if (m_renderer->getPoseSlotManager().getPoseVersion() != m_lastPoseVersion)
		{
			comparePosedShadowCasters();
		}
		for (RenderObjectId id : m_alwaysInvalidateCasters)
		{
			addShadowInvalidation(objects.getBoundsForId(id));
		}
	}

	void RealtimeSceneResources::compareAllObjects()
	{
		++m_comparisonCount;
		const size_t count = m_renderer->getRenderObjectManager().getNumberOfObjects();
		for (size_t i = 0; i < count; ++i)
		{
			compareObject(i);
		}

		for (RenderedObjectState& state : m_objectStates)
		{
			if (state.exists && state.lastSeenComparison != m_comparisonCount)
			{
				forgetObject(state);
			}
		}
	}

	//against the last time it was compared, so for shadows it does not matter how many frames passed in between: a changed caster
	//invalidates where it was and where it is now
	void RealtimeSceneResources::compareObject(size_t dataIndex)
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const mat4& objToWorld = objects.getAllWorldMatrices()[dataIndex];
		const MeshIndex mesh = objects.getAllMeshes()[dataIndex];
		const RenderObjectPose& pose = objects.getAllPoses()[dataIndex];
		const uint32_t firstMeshEntry = uint32_t(m_meshMngr->getFirstEntryIndex(mesh, pose));
		const AABB& bounds = objects.getAllBounds()[dataIndex];
		const uint32_t flags = objects.getAllFlags()[dataIndex];
		const bool castShadow = (flags & RENDEROBJECT_FLAG_CAST_SHADOW) != 0;
		const bool alwaysInvalidate = castShadow && (flags & RENDEROBJECT_FLAG_SHADOW_ALWAYS_INVALIDATE) != 0;
		const uint64_t poseVersion = pose.hasSlot() ? m_renderer->getPoseSlotManager().getPoseVersionForId(pose.slot) : 0;

		RenderedObjectState& state = m_objectStates[objects.getAllIds()[dataIndex]];
		const bool hasPreviousSurface = state.exists && state.mesh == mesh;
		const bool moved = hasPreviousSurface && state.objToWorld != objToWorld;
		if (m_frameHistory.isValid() && hasPreviousSurface && (moved || state.firstMeshEntry != firstMeshEntry))
		{
			//the previous entry still exists, an object keeps its last pose slot until the commit after the switch
			m_instanceMotion.addMovedObject(dataIndex, state.objToWorld, objToWorld, int32_t(state.firstMeshEntry) - int32_t(firstMeshEntry));
		}
		else if (m_frameHistory.isValid() && !hasPreviousSurface)
		{
			m_instanceMotion.addObjectWithoutPrevious(dataIndex);
		}

		if (!hasPreviousSurface)
		{
			if (state.exists)
			{
				m_replacedObjectBounds.push_back(state.bounds);
			}
			m_replacedObjectBounds.push_back(bounds);
		}

		const bool changed = !hasPreviousSurface || moved || state.castShadow != castShadow || state.poseSlot != pose.slot ||
			state.poseVersion != poseVersion || state.bounds.min != bounds.min || state.bounds.max != bounds.max;
		if (changed && state.castShadow)
		{
			addShadowInvalidation(state.bounds);
		}
		if (changed && castShadow)
		{
			addShadowInvalidation(bounds);
		}

		const bool wasPosed = state.isPosedShadowCaster();
		m_shadowCasterListsOutdated |= state.alwaysInvalidate != alwaysInvalidate;
		state = { objToWorld, mesh, firstMeshEntry, pose.slot, poseVersion, bounds, castShadow, alwaysInvalidate, true, m_comparisonCount };
		m_shadowCasterListsOutdated |= state.isPosedShadowCaster() != wasPosed;
	}

	void RealtimeSceneResources::forgetObject(RenderedObjectState& state)
	{
		if (state.castShadow)
		{
			addShadowInvalidation(state.bounds);
		}
		if (state.exists)
		{
			m_replacedObjectBounds.push_back(state.bounds);
		}
		m_shadowCasterListsOutdated |= state.isPosedShadowCaster() || state.alwaysInvalidate;
		state = {};
	}

	void RealtimeSceneResources::gatherShadowCasterLists()
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const RenderObjectId* ids = objects.getAllIds();
		const RenderObjectPose* poses = objects.getAllPoses();
		const uint32_t* flags = objects.getAllFlags();
		const size_t count = objects.getNumberOfObjects();
		m_posedShadowCasters.clear();
		m_alwaysInvalidateCasters.clear();
		for (size_t i = 0; i < count; ++i)
		{
			if ((flags[i] & RENDEROBJECT_FLAG_CAST_SHADOW) == 0) continue;
			if (poses[i].hasSlot())
			{
				m_posedShadowCasters.push_back(ids[i]);
			}
			if ((flags[i] & RENDEROBJECT_FLAG_SHADOW_ALWAYS_INVALIDATE) != 0)
			{
				m_alwaysInvalidateCasters.push_back(ids[i]);
			}
		}
		m_shadowCasterListsOutdated = false;
	}

	//the ones that only got a new pose. The parts of one character are neighbours with the same transform, they share a box
	void RealtimeSceneResources::comparePosedShadowCasters()
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const PoseSlotManager& slots = m_renderer->getPoseSlotManager();

		AABB box = AABB::createEmpty();
		const mat4* boxTransform = nullptr;
		for (RenderObjectId id : m_posedShadowCasters)
		{
			RenderedObjectState& state = m_objectStates[id];
			uint64_t poseVersion = slots.getPoseVersionForId(state.poseSlot);
			if (poseVersion == state.poseVersion) continue;

			if (boxTransform != nullptr && *boxTransform != state.objToWorld)
			{
				addShadowInvalidation(box);
				box = AABB::createEmpty();
			}
			boxTransform = &state.objToWorld;
			const AABB& bounds = objects.getBoundsForId(id);
			box.encapsulate(state.bounds);
			box.encapsulate(bounds);
			state.bounds = bounds;
			state.poseVersion = poseVersion;
		}
		if (boxTransform != nullptr)
		{
			addShadowInvalidation(box);
		}
	}

	void RealtimeSceneResources::logMotionStatistics() const
	{
		if (!m_frameHistory.isValid())
		{
			YAPT_LOG_DEBUG("Realtime motion: no history in frame %llu, %s", (unsigned long long)m_renderer->getFrameIndex(), m_frameHistory.getInvalidReason());
		}
		const RealtimeInstanceMotion::Statistics& stats = m_instanceMotion.getStatistics();
		if (stats.movedObjects > 0 || stats.uploadedBytes > 0)
		{
			YAPT_LOG_DEBUG("Realtime motion: %zu moved objects, %zu without a previous position, %zu words written, %zu bytes uploaded",
				stats.movedObjects, stats.objectsWithoutPrevious, stats.writtenWords, stats.uploadedBytes);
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
