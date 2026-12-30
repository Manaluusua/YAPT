#pragma once

#include <Renderer/Shared/RenderObjectManager.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Light.h>
#include <Common/GrowingMultiProducerPendingList.h>
#include <Common/Vector.h>
#include <array>

namespace YAPT
{
	class CRenderer;
	class LightProxy;

	struct PunctualLightParameters
	{
		LightType type;
		vec3p positionWS;
		vec3p directionWS; //emission direction, normalized
		vec3p intensity; //color * intensity
		float cosInnerAngle;
		float cosOuterAngle;
		uint32_t castShadow;
		uint32_t lightId; //unique for the light's lifetime, unlike its index in getAllPunctualLights
		//getPunctualLightVersion of the last commit that created or changed the light
		uint64_t changeVersion;
	};

	/**
		Keeps track of everything that emits light: emissive mesh submeshes (gathered from render objects each time objects are added, removed or get
		another mesh or material, or a material changes)
		and explicitly created punctual lights.
	*/
	class LightManager
	{
		friend class LightProxy;
	public:

		struct LightReference
		{
			LightReference() = default;
			LightReference(RenderObjectId id, size_t sm)
				:objectId(id),
				submeshIndex(sm)
			{

			}
			RenderObjectId objectId;
			size_t submeshIndex;
		};

		LightManager(CRenderer* renderer);
		~LightManager();

		LightProxy* createLight(LightType type);
		void lightReleased(LightProxy* light);

		void commitChanges();

		//once after every commit
		JobHandle update(JobSystem& pool, JobHandle deps);

		//complete once the jobs of update are done. The submeshes of an object are next to each other
		RENDERER_MODULE_INTERFACE const LightReference* getAllLightReferences() const;
		RENDERER_MODULE_INTERFACE size_t getLightReferenceCount() const;
		//bumped whenever the references are gathered again, which includes every change of the layout version, a material or an object's materials
		RENDERER_MODULE_INTERFACE uint64_t getLightReferenceVersion() const;

		RENDERER_MODULE_INTERFACE const PunctualLightParameters* getAllPunctualLights() const;
		RENDERER_MODULE_INTERFACE size_t getPunctualLightCount() const;

		//bumped on every commit that created, changed or destroyed punctual lights
		RENDERER_MODULE_INTERFACE uint64_t getPunctualLightVersion() const;

	private:

		static constexpr size_t MAX_GATHER_JOBS = 8;

		struct GatherLightsJob
		{
			MaterialManager* matMngr;
			MeshManager* meshMngr;
			MaterialPerSubmeshArray* materials;
			const MeshIndex* meshes;
			const RenderObjectId* ids;
			size_t offset;
			size_t count;

			Vector<LightReference> referencesFound;
		};

		void lightChanged(LightProxy* light);
		void addToChangedListIfNotAdded(LightProxy* light);
		static void fillParameters(const LightProxy* src, PunctualLightParameters& dst);

		bool areLightReferencesOutdated();
		void mergeLightReferences();

		CRenderer* m_renderer;
		std::array<GatherLightsJob, MAX_GATHER_JOBS> m_gatherLightsJobs;

		Vector<LightReference> m_lightReferences;
		uint64_t m_lightReferenceVersion = 0;
		uint64_t m_lastLayoutVersion = 0;

		Vector<LightProxy*> m_punctualLights; //proxy _id is the index in this array
		Vector<PunctualLightParameters> m_punctualLightsPacked;
		GrowingMultiProducerPendingList<LightProxy*> m_changedLights;
		bool m_punctualLightsChanged;
		uint64_t m_punctualLightVersion = 0;
		uint32_t m_nextLightId = 0;
	};
}

