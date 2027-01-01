#include <RealtimeRenderer/RealtimeLightTree.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeSceneResources.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/RenderObjectProxy.h>
#include <Common/Profiler.h>
#include <algorithm>

namespace YAPT
{
	namespace
	{
		constexpr uint32_t NO_EMITTER = uint32_t(-1);

		float luminance(const vec3& color)
		{
			return glm::dot(color, vec3(0.2126f, 0.7152f, 0.0722f));
		}

		//lights below the first child of a node. Its nodes follow the node directly, then come the ones of the second child
		size_t getFirstChildLightCount(size_t lightCount)
		{
			return (lightCount + 1) / 2;
		}

		size_t calculateNodeCount(size_t lightCount)
		{
			return lightCount > 0 ? 2 * lightCount - 1 : 0;
		}
	}

	RealtimeLightTree::Tree::Tree(bool keepsLargestLimit)
		:m_subtreeJobs{},
		m_subtreeLevels(0),
		m_keepsLargestLimit(keepsLargestLimit),
		m_hasChanged(false),
		m_needsRebuild(false),
		m_refitCount(0)
	{

	}

	void RealtimeLightTree::Tree::beginUpdate(size_t lightCount)
	{
		m_hasChanged = lightCount != m_lights.size();
		m_needsRebuild = m_hasChanged;
		m_lights.resize(lightCount);
		m_order.resize(lightCount);
		m_nodes.resize(calculateNodeCount(lightCount));
		m_subtreeLevels = lightCount < MIN_LIGHTS_TO_SPLIT ? 0 : MAX_SUBTREE_LEVELS;
	}

	JobHandle RealtimeLightTree::Tree::submitUpdate(JobScheduler& jobs, JobFunc gatherLights, void* userData)
	{
		const JobHandle gathered = jobs.submit(gatherLights, userData);
		JobHandle subtrees[1 << MAX_SUBTREE_LEVELS];
		const size_t subtreeCount = size_t(1) << m_subtreeLevels;
		for (size_t i = 0; i < subtreeCount; ++i)
		{
			m_subtreeJobs[i] = { this, i };
			subtrees[i] = jobs.submit([](void* usrData)
				{
					YAPT_PROFILE_SCOPE("Update light tree");
					const SubtreeJob* job = static_cast<const SubtreeJob*>(usrData);
					Tree* tree = job->tree;
					if (tree->m_hasChanged && !tree->m_lights.empty())
					{
						tree->updateNodes(tree->getSubtree(tree->m_subtreeLevels, job->subtree));
					}
				}, &m_subtreeJobs[i], &gathered, 1);
		}
		return jobs.combineDependencies(subtrees, subtreeCount);
	}

	void RealtimeLightTree::Tree::setLight(size_t i, const Light& light)
	{
		Light& current = m_lights[i];
		m_needsRebuild |= current.id != light.id;
		m_hasChanged |= m_needsRebuild || current.index != light.index || current.center != light.center || current.power != light.power || current.limit != light.limit;
		current = light;
	}

	void RealtimeLightTree::Tree::prepareSubtrees()
	{
		if (!m_hasChanged) return;

		m_needsRebuild |= m_refitCount >= MAX_REFITS;
		m_refitCount = m_needsRebuild ? 0 : m_refitCount + 1;
		if (!m_needsRebuild) return;

		for (size_t i = 0; i < m_order.size(); ++i)
		{
			m_order[i] = uint32_t(i);
		}
		for (size_t level = 0; level < m_subtreeLevels; ++level)
		{
			for (size_t i = 0; i < size_t(1) << level; ++i)
			{
				sortIntoHalves(getSubtree(level, i));
			}
		}
	}

	bool RealtimeLightTree::Tree::finishUpdate()
	{
		if (m_hasChanged)
		{
			for (size_t level = m_subtreeLevels; level-- > 0;)
			{
				for (size_t i = 0; i < size_t(1) << level; ++i)
				{
					combineChildren(getSubtree(level, i));
				}
			}
		}
		return m_hasChanged;
	}

	//i: one of the 2^level nodes that are that many levels below the root
	RealtimeLightTree::Tree::Range RealtimeLightTree::Tree::getSubtree(size_t level, size_t i) const
	{
		Range range = { 0, 0, m_lights.size() };
		while (level-- > 0)
		{
			const size_t firstCount = getFirstChildLightCount(range.lightCount);
			if (((i >> level) & 1) == 0)
			{
				range = { range.node + 1, range.firstLight, firstCount };
			}
			else
			{
				range = { range.node + 1 + calculateNodeCount(firstCount), range.firstLight + firstCount, range.lightCount - firstCount };
			}
		}
		return range;
	}

	void RealtimeLightTree::Tree::sortIntoHalves(const Range& range)
	{
		uint32_t* begin = m_order.data() + range.firstLight;
		uint32_t* end = begin + range.lightCount;
		vec3 boundsMin = vec3(m_lights[*begin].center);
		vec3 boundsMax = boundsMin;
		for (const uint32_t* light = begin + 1; light != end; ++light)
		{
			boundsMin = glm::min(boundsMin, vec3(m_lights[*light].center));
			boundsMax = glm::max(boundsMax, vec3(m_lights[*light].center));
		}
		const vec3 size = boundsMax - boundsMin;
		const int axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
		const Light* lights = m_lights.data();
		std::nth_element(begin, begin + getFirstChildLightCount(range.lightCount), end, [lights, axis](uint32_t a, uint32_t b) { return lights[a].center[axis] < lights[b].center[axis]; });
	}

	void RealtimeLightTree::Tree::updateNodes(const Range& range)
	{
		if (range.lightCount == 1)
		{
			const Light& light = m_lights[m_order[range.firstLight]];
			m_nodes[range.node] = { light.center, light.power, light.center, light.limit };
			return;
		}
		if (m_needsRebuild)
		{
			sortIntoHalves(range);
		}
		const size_t firstCount = getFirstChildLightCount(range.lightCount);
		updateNodes({ range.node + 1, range.firstLight, firstCount });
		updateNodes({ range.node + 1 + calculateNodeCount(firstCount), range.firstLight + firstCount, range.lightCount - firstCount });
		combineChildren(range);
	}

	void RealtimeLightTree::Tree::combineChildren(const Range& range)
	{
		const LightTreeNode& a = m_nodes[range.node + 1];
		const LightTreeNode& b = m_nodes[range.node + 1 + calculateNodeCount(getFirstChildLightCount(range.lightCount))];
		m_nodes[range.node] = { vec3p(glm::min(vec3(a.boundsMin), vec3(b.boundsMin))), a.power + b.power, vec3p(glm::max(vec3(a.boundsMax), vec3(b.boundsMax))),
			m_keepsLargestLimit ? glm::max(a.limit, b.limit) : glm::min(a.limit, b.limit) };
	}

	RealtimeLightTree::RealtimeLightTree()
		:m_renderer(nullptr),
		m_sceneResources(nullptr),
		m_lightData(nullptr),
		m_punctualTree(true),
		m_emitterTree(false),
		m_updatesPunctualTree(false),
		m_updatesEmitterTree(false),
		m_uploadsEverything(false),
		m_allEmittersChanged(true),
		m_lastLightVersion(0),
		m_lastEmitterVersion(0),
		m_lastObjectVersion(0),
		m_lastMeshVersion(0),
		m_lastPoseVersion(0),
		m_nodesBuffer(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_indicesBuffer(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false)
	{

	}

	void RealtimeLightTree::init(CRenderer* renderer, const RealtimeSceneResources* sceneResources, const RealtimeLightData* lightData)
	{
		m_renderer = renderer;
		m_sceneResources = sceneResources;
		m_lightData = lightData;
		m_nodesBuffer.init(renderer->getGfxHandle());
		m_indicesBuffer.init(renderer->getGfxHandle());
	}

	void RealtimeLightTree::shutdown()
	{
		m_nodesBuffer.free();
		m_indicesBuffer.free();
	}

	JobHandle RealtimeLightTree::update(JobScheduler& jobs)
	{
		YAPT_PROFILE_FUNCTION();
		m_updatesPunctualTree = m_lightData->getVersion() != m_lastLightVersion;
		m_lastLightVersion = m_lightData->getVersion();
		m_updatesEmitterTree = findChangedEmitters();
		if (!m_updatesPunctualTree && !m_updatesEmitterTree)
		{
			return {};
		}

		const size_t directionalLightCount = m_lightData->getDirectionalLightCount();
		const size_t punctualLightCount = m_lightData->getLightCount() - directionalLightCount;
		const size_t emitterCount = m_renderer->getLightManager()->getLightReferenceCount();
		m_uploadsEverything = punctualLightCount != m_punctualTree.getLightCount() || directionalLightCount != m_directionalLights.size();
		m_directionalLights.resize(directionalLightCount);
		m_punctualTree.beginUpdate(punctualLightCount);
		m_emitterTree.beginUpdate(emitterCount);
		m_emitterSources.resize(emitterCount);

		const size_t nodeCount = m_punctualTree.getNodeCount() + m_emitterTree.getNodeCount();
		if (m_nodesBuffer.getAllocatedEntryCount() < glm::max(nodeCount, size_t(1)))
		{
			m_nodesBuffer.allocate(glm::max(nodeCount + nodeCount / 2, size_t(64)), "GILightNodes");
			m_uploadsEverything = true;
		}
		const size_t indexCount = m_lightData->getLightCount() + emitterCount;
		if (m_indicesBuffer.getAllocatedEntryCount() < glm::max(indexCount, size_t(1)))
		{
			m_indicesBuffer.allocate(glm::max(indexCount + indexCount / 2, size_t(64)), "GILightIndices");
			m_uploadsEverything = true;
		}

		JobHandle trees[2] = {};
		if (m_updatesPunctualTree)
		{
			trees[0] = m_punctualTree.submitUpdate(jobs, [](void* usrData) { static_cast<RealtimeLightTree*>(usrData)->gatherPunctualLights(); }, this);
		}
		if (m_updatesEmitterTree)
		{
			trees[1] = m_emitterTree.submitUpdate(jobs, [](void* usrData) { static_cast<RealtimeLightTree*>(usrData)->updateEmitters(); }, this);
		}
		return jobs.submit([](void* usrData) { static_cast<RealtimeLightTree*>(usrData)->upload(); }, this, trees, countOf(trees));
	}

	bool RealtimeLightTree::findChangedEmitters()
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const PoseSlotManager& poses = m_renderer->getPoseSlotManager();
		const uint64_t emitterVersion = m_renderer->getLightManager()->getLightReferenceVersion();
		const uint64_t meshVersion = m_renderer->getMeshManager().getVersion();
		const uint64_t objectVersion = objects.getVersion();
		const bool missedChanges = objectVersion != m_lastObjectVersion && objects.getDeltaBaseVersion() != m_lastObjectVersion;

		m_changedEmitters.clear();
		m_allEmittersChanged = emitterVersion != m_lastEmitterVersion || meshVersion != m_lastMeshVersion || missedChanges;
		const size_t emitterCount = m_emitterTree.getLightCount();
		if (!m_allEmittersChanged && emitterCount > 0)
		{
			const LightManager::LightReference* references = m_renderer->getLightManager()->getAllLightReferences();
			if (objectVersion != m_lastObjectVersion)
			{
				const RenderObjectId* ids;
				size_t count;
				objects.getModifiedEntries(ids, count);
				const uint32_t* reasons = objects.getModifiedReasons();
				for (size_t i = 0; i < count; ++i)
				{
					for (size_t e = m_firstEmitters[ids[i]]; e < emitterCount && references[e].objectId == ids[i]; ++e)
					{
						m_changedEmitters.push_back(uint32_t(e));
						m_allEmittersChanged |= (reasons[i] & RenderObjectProxy::RENDEROBJECTSTATE_POSE_SLOT_CHANGED) != 0;
					}
				}
			}
			if (poses.getPoseVersion() != m_lastPoseVersion)
			{
				for (uint32_t e : m_posedEmitters)
				{
					if (poses.getPoseVersionForId(objects.getPoseForId(references[e].objectId).slot) > m_lastPoseVersion)
					{
						m_changedEmitters.push_back(e);
					}
				}
			}
		}

		m_lastEmitterVersion = emitterVersion;
		m_lastMeshVersion = meshVersion;
		m_lastObjectVersion = objectVersion;
		m_lastPoseVersion = poses.getPoseVersion();
		return m_allEmittersChanged || !m_changedEmitters.empty();
	}

	void RealtimeLightTree::gatherPunctualLights()
	{
		YAPT_PROFILE_FUNCTION();
		const LightManager& lightMngr = *m_renderer->getLightManager();
		const PunctualLightParameters* lights = lightMngr.getAllPunctualLights();
		size_t punctualCount = 0;
		size_t directionalCount = 0;
		for (size_t i = 0; i < lightMngr.getPunctualLightCount(); ++i)
		{
			const PunctualLightParameters& light = lights[i];
			if (light.type == LightType::DIRECTIONAL)
			{
				m_directionalLights[directionalCount++] = uint32_t(i);
				continue;
			}
			//a spot light is as bright as a point light, but only within its cone. With its power, the few points in a narrow cone would hardly ever pick it
			const float coneShare = light.type == LightType::SPOT ? 0.5f * (1.f - light.cosOuterAngle) : 1.f;
			m_punctualTree.setLight(punctualCount++, { light.positionWS, luminance(vec3(light.intensity)) * glm::sqrt(coneShare), m_lightData->getLightRange(light), uint32_t(i), light.lightId });
		}
		m_punctualTree.prepareSubtrees();
	}

	void RealtimeLightTree::updateEmitters()
	{
		YAPT_PROFILE_FUNCTION();
		if (m_allEmittersChanged)
		{
			RenderObjectManager& objects = m_renderer->getRenderObjectManager();
			const LightManager::LightReference* references = m_renderer->getLightManager()->getAllLightReferences();
			m_posedEmitters.clear();
			m_firstEmitters.assign(objects.getHighestId() + 1, NO_EMITTER);
			for (size_t e = 0; e < m_emitterTree.getLightCount(); ++e)
			{
				updateEmitter(e);
				const RenderObjectId id = references[e].objectId;
				m_firstEmitters[id] = glm::min(m_firstEmitters[id], uint32_t(e));
				if (objects.getPoseForId(id).hasSlot())
				{
					m_posedEmitters.push_back(uint32_t(e));
				}
			}
		}
		else
		{
			for (uint32_t e : m_changedEmitters)
			{
				updateEmitter(e);
			}
		}
		m_emitterTree.prepareSubtrees();
	}

	void RealtimeLightTree::updateEmitter(size_t emitter)
	{
		RenderObjectManager& objects = m_renderer->getRenderObjectManager();
		const LightManager::LightReference& reference = m_renderer->getLightManager()->getAllLightReferences()[emitter];
		const size_t object = objects.getDataIndexForRenderObjectId(reference.objectId);
		const mat4& objToWorld = objects.getAllWorldMatrices()[object];
		const RenderObjectPose& pose = objects.getAllPoses()[object];
		const MaterialIndex materialIndex = objects.getAllMaterials()[object].getMaterialIDForSubmeshIndex(reference.submeshIndex);
		const MaterialParameters& material = m_renderer->getMaterialManager().getMaterialInternal(materialIndex)->getMaterialParams();

		//the same sphere as in isSampledEmitter
		AABB bounds = pose.hasSlot() ? m_renderer->getPoseSlotManager().getPoseSlotInternal(pose.slot).getBounds() :
			m_renderer->getMeshManager().getMeshInternal(objects.getAllMeshes()[object])->getSubmesh(reference.submeshIndex).bounds;
		const vec3 scale = vec3(glm::length(vec3(objToWorld[0])), glm::length(vec3(objToWorld[1])), glm::length(vec3(objToWorld[2])));

		Tree::Light light;
		light.center = vec3p(vec3(objToWorld * vec4(bounds.center(), 1.f)));
		light.limit = bounds.radius() * glm::max(scale.x, glm::max(scale.y, scale.z));
		light.index = uint32_t(m_sceneResources->getInstanceData().getInstanceOffset(object) + reference.submeshIndex);
		light.id = (uint64_t(reference.objectId) << 16) + reference.submeshIndex;

		//half the surface of the box. Emissive textures are left out
		const vec3 size = bounds.size() * scale;
		const float area = size.x * size.y + size.y * size.z + size.z * size.x;
		const float sides = (material.materialMask & MaterialMask_TwoSided) != 0 ? 2.f : 1.f;
		light.power = luminance(vec3(material.emissive)) * area * sides;
		m_emitterTree.setLight(emitter, light);

		GILightSource& source = m_emitterSources[emitter];
		source.id = light.id;
		source.position = light.center;
		//from afar, a surface is seen with a quarter of its area on average
		source.range = light.power > 0.f ? light.limit + RealtimeLightData::computeRange(vec3(0.5f * light.power), m_lightData->getLuminanceCutoff()) : 0.f;
		source.color = vec3p(vec3(material.emissive) * (area * sides));
		source.axes[0] = vec3p(vec3(objToWorld[0]) / glm::max(scale.x, 1e-20f));
		source.axes[1] = vec3p(vec3(objToWorld[1]) / glm::max(scale.y, 1e-20f));
		source.properties = material.emissiveTex.textureIndex;
	}

	void RealtimeLightTree::upload()
	{
		YAPT_PROFILE_FUNCTION();
		if ((m_updatesPunctualTree && m_punctualTree.finishUpdate()) || m_uploadsEverything)
		{
			uploadTree(m_punctualTree, 0, 0);
		}
		if ((m_updatesPunctualTree || m_uploadsEverything) && !m_directionalLights.empty())
		{
			memcpy(m_indicesBuffer.map(m_punctualTree.getLightCount(), m_directionalLights.size()), m_directionalLights.data(), m_directionalLights.size() * sizeof(uint32_t));
			m_indicesBuffer.unmap();
		}
		if ((m_updatesEmitterTree && m_emitterTree.finishUpdate()) || m_uploadsEverything)
		{
			uploadTree(m_emitterTree, m_punctualTree.getNodeCount(), m_punctualTree.getLightCount() + m_directionalLights.size());
		}
	}

	void RealtimeLightTree::uploadTree(const Tree& tree, size_t firstNode, size_t firstIndex)
	{
		if (tree.getLightCount() == 0) return;

		memcpy(m_nodesBuffer.map(firstNode, tree.getNodeCount()), tree.getNodes(), tree.getNodeCount() * sizeof(LightTreeNode));
		m_nodesBuffer.unmap();

		uint32_t* indices = reinterpret_cast<uint32_t*>(m_indicesBuffer.map(firstIndex, tree.getLightCount()));
		for (size_t i = 0; i < tree.getLightCount(); ++i)
		{
			indices[i] = tree.getLightIndex(i);
		}
		m_indicesBuffer.unmap();
	}
}
