#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/MaterialManager.h>
#include <Renderer/Shared/MeshManager.h>
#include <Renderer/Shared/RenderObjectProxy.h>
#include <Renderer/Shared/LightProxy.h>
#include <Renderer/Shared/SyncPointCheck.h>
#include <Common/JobSystem.h>
#include <algorithm>

namespace YAPT
{
	LightManager::LightManager(CRenderer* renderer)
		:m_renderer(renderer),
		m_lightReferencesCacheValid(false),
		m_changedLights(64),
		m_punctualLightsChanged(false)
	{

	}
	LightManager::~LightManager()
	{

	}

	LightProxy* LightManager::createLight(LightType type)
	{
		YAPT_RENDERER_CALL_SUBMITTING_THREAD();
		LightProxy* light = new LightProxy(this, type, m_nextLightId++);
		light->_lightState = LightProxy::LIGHTSTATE_CREATED;
		*m_changedLights.add(1) = light;
		return light;
	}

	void LightManager::lightReleased(LightProxy* light)
	{
		YAPT_RENDERER_CALL();
		addToChangedListIfNotAdded(light);
		light->_lightState |= LightProxy::LIGHTSTATE_DESTROYED;
	}

	void LightManager::lightChanged(LightProxy* light)
	{
		YAPT_RENDERER_CALL();
		addToChangedListIfNotAdded(light);
		light->_lightState |= LightProxy::LIGHTSTATE_MODIFIED;
	}

	void LightManager::addToChangedListIfNotAdded(LightProxy* light)
	{
		if (light->_lightState == LightProxy::LIGHTSTATE_NOCHANGES)
		{
			*m_changedLights.add(1) = light;
		}
	}

	void LightManager::commitChanges()
	{
		m_punctualLightsChanged = m_changedLights.count() > 0;
		uint64_t newVersion = m_punctualLightVersion + 1;

		for (LightProxy* light : m_changedLights.getAll())
		{
			size_t state = light->_lightState;
			bool created = (state & LightProxy::LIGHTSTATE_CREATED) != 0;
			bool destroyed = (state & LightProxy::LIGHTSTATE_DESTROYED) != 0;

			if (created && destroyed)
			{
				delete light;
				continue;
			}

			if (created)
			{
				light->_id = m_punctualLights.size();
				m_punctualLights.push_back(light);
			}

			if (destroyed)
			{
				size_t index = light->_id;
				m_punctualLights[index] = m_punctualLights.back();
				m_punctualLights[index]->_id = index;
				m_punctualLights.pop_back();
				delete light;
				continue;
			}

			light->m_changeVersion = newVersion;
			light->_lightState = LightProxy::LIGHTSTATE_NOCHANGES;
		}
		m_changedLights.clear();

		if (m_punctualLightsChanged)
		{
			m_punctualLightVersion = newVersion;
			m_punctualLightsPacked.resize(m_punctualLights.size());
			for (size_t i = 0; i < m_punctualLights.size(); ++i)
			{
				fillParameters(m_punctualLights[i], m_punctualLightsPacked[i]);
			}
		}
	}

	void LightManager::fillParameters(const LightProxy* src, PunctualLightParameters& dst)
	{
		dst.type = src->m_type;
		dst.positionWS = vec3p(src->m_transform[3]);
		vec3 dir = mat3(src->m_transform) * s_worldForward;
		float dirLen = glm::length(dir);
		dst.directionWS = dirLen > 0.f ? dir / dirLen : s_worldForward;
		dst.intensity = src->m_color * glm::max(0.f, src->m_intensity);
		dst.cosInnerAngle = glm::cos(src->m_spotInnerAngle);
		dst.cosOuterAngle = glm::cos(src->m_spotOuterAngle);
		dst.castShadow = src->m_castShadow ? 1 : 0;
		dst.lightId = src->m_lightId;
		dst.changeVersion = src->m_changeVersion;
	}

	bool LightManager::areLightReferencesOutdated()
	{
		const RenderObjectManager& roMngr = m_renderer->getRenderObjectManager();
		const bool layoutChanged = roMngr.getLayoutVersion() != m_lastLayoutVersion;
		m_lastLayoutVersion = roMngr.getLayoutVersion();
		if (layoutChanged || m_renderer->getMaterialManager().hasChanges()) return true;

		const RenderObjectId* modifiedIds;
		size_t modifiedCount;
		roMngr.getModifiedEntries(modifiedIds, modifiedCount);
		const uint32_t* reasons = roMngr.getModifiedReasons();
		return std::any_of(reasons, reasons + modifiedCount, [](uint32_t r) { return (r & RenderObjectProxy::RENDEROBJECTSTATE_MATERIAL_CHANGED) != 0; });
	}

	JobHandle LightManager::update(JobSystem& pool, JobHandle deps)
	{
		if (!areLightReferencesOutdated()) return {};

		RenderObjectManager& roMngr = m_renderer->getRenderObjectManager();
		constexpr size_t MIN_ITEMS_PER_JOB = 100;
		size_t count = roMngr.getNumberOfObjects();
		size_t numberOfJobs = max(size_t(1), min(size_t(MAX_GATHER_JOBS), count / MIN_ITEMS_PER_JOB));
		size_t operationsPerJob = (count + numberOfJobs - 1) / numberOfJobs;

		std::array<JobHandle, MAX_GATHER_JOBS> lightJobs;

		m_lightReferencesCache.clear();
		m_lightReferencesCacheValid = false;

		auto gatherLightsFunc = [](void* usrData)
		{
			GatherLightsJob* item = static_cast<GatherLightsJob*>(usrData);
			item->referencesFound.clear();
			for (size_t i = 0; i < item->count; ++i)
			{
				size_t index = item->offset + i;
				const MaterialPerSubmeshArray& materialsPerSubmesh = item->materials[index];
				if (materialsPerSubmesh.empty()) continue;

				const size_t submeshCount = item->meshMngr->getMeshInternal(item->meshes[index])->getSubmeshCount();
				for (size_t sm = 0; sm < submeshCount; ++sm)
				{
					MaterialIndex matID = materialsPerSubmesh.getMaterialIDForSubmeshIndex(sm);
					const MaterialParameters& matParams = item->matMngr->getMaterialInternal(matID)->getMaterialParams();

					if ((glm::dot(matParams.emissive, vec3p(1, 1, 1)) > 0) || matParams.emissiveTex.textureIndex != TEX_UNBOUND_INDEX)
					{
						RenderObjectId id = item->ids[index];
						item->referencesFound.emplace_back(id, sm);
					}
				}

			}
		};

		MaterialPerSubmeshArray* allMaterialReferences = roMngr.getAllMaterials();
		const RenderObjectId* ids = roMngr.getAllIds();

		size_t offset = 0;
		for (size_t i = 0; i < numberOfJobs; ++i)
		{
			GatherLightsJob& item = m_gatherLightsJobs[i];
			item.matMngr = &m_renderer->getMaterialManager();
			item.meshMngr = &m_renderer->getMeshManager();
			item.materials = allMaterialReferences;
			item.meshes = roMngr.getAllMeshes();
			item.ids = ids;
			item.count = min(operationsPerJob, count - offset);
			item.offset = offset;
			offset += item.count;

		}

		for (size_t i = numberOfJobs; i < MAX_GATHER_JOBS; ++i)
		{
			m_gatherLightsJobs[i].referencesFound.clear();
		}


		for (size_t i = 0; i < numberOfJobs; ++i)
		{
			lightJobs[i] = pool.submit(gatherLightsFunc, &m_gatherLightsJobs[i], &deps, 1);
		}

		return pool.combineDependencies(lightJobs.data(), numberOfJobs);
	}

	void LightManager::checkLightCacheValid() const
	{
		if (m_lightReferencesCacheValid) return;

		size_t lightCount = 0;
		for (size_t i = 0; i < MAX_GATHER_JOBS; ++i)
		{
			lightCount += m_gatherLightsJobs[i].referencesFound.size();
		}

		m_lightReferencesCache.reserve(lightCount);

	
		for (size_t i = 0; i < MAX_GATHER_JOBS; ++i)
		{
			const Vector<LightReference>& references = m_gatherLightsJobs[i].referencesFound;
			for (size_t k = 0; k < references.size(); ++k)
			{
				m_lightReferencesCache.push_back(references[k]);
			}
		}

		m_lightReferencesCacheValid = true;
	}

	const LightManager::LightReference* LightManager::getAllLightReferences() const
	{
		checkLightCacheValid();
		return m_lightReferencesCache.data();
	}

	size_t LightManager::getLightReferenceCount() const
	{
		checkLightCacheValid();
		return m_lightReferencesCache.size();
	}

	const PunctualLightParameters* LightManager::getAllPunctualLights() const
	{
		return m_punctualLightsPacked.data();
	}

	size_t LightManager::getPunctualLightCount() const
	{
		return m_punctualLightsPacked.size();
	}

	uint64_t LightManager::getPunctualLightVersion() const
	{
		return m_punctualLightVersion;
	}
}
