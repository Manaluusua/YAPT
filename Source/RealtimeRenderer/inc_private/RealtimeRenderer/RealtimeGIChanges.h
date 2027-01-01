#pragma once

#include <Math/Math.h>
#include <Math/AABB.h>
#include <Common/Vector.h>
#include <realtime/gi/giTypes.h>

namespace YAPT
{
	class LightManager;
	class RealtimeLightData;
	class RealtimeLightTree;

	//a light, an emissive submesh or the environment, with everything that the light around it depends on
	struct GILightSource
	{
		uint64_t id;
		vec3p position;
		float range; //how far its light reaches, 0 without any
		vec3p color; //with its brightness
		vec3p axes[2]; //normalized
		uint32_t properties; //everything that can't change a little
	};

	//Finds out where light changes: a list of spheres, in which averages of earlier frames are wrong. A sphere stays in the list for some frames, because
	//the light that surfaces give to each other needs several updates to change
	class RealtimeGIChanges
	{
	public:

		struct Inputs
		{
			uint32_t frame; //GIConstants::frame
			uint32_t durationInFrames;
			GILightSource environment; //its range is EVERYWHERE, or 0
			const LightManager* lights;
			const RealtimeLightData* lightData;
			const RealtimeLightTree* lightTree;
			//of the objects that were created or destroyed
			const AABB* objectBounds;
			size_t objectCount;
		};

		static constexpr float EVERYWHERE = 1e18f; //its square is still a float

		RealtimeGIChanges();

		//the next update doesn't report changes, because there are no averages yet
		void reset() { m_isFirstUpdate = true; }
		void update(const Inputs& inputs);

		//spheres that were added in this frame, before similar ones were merged
		uint32_t getNewChangeCount() const { return m_newChangeCount; }
		uint32_t getSphereCount() const { return (uint32_t)m_spheres.size(); }
		//xyz: center, w: squared radius
		vec4p getSphere(size_t i) const { return vec4p(m_spheres[i].center, m_spheres[i].radius * m_spheres[i].radius); }

	private:

		struct Sphere
		{
			vec3 center;
			float radius;
			uint32_t endFrame;
		};

		static bool hasChanged(const GILightSource& a, const GILightSource& b);
		static Sphere enclose(const Sphere& a, const Sphere& b);

		void compareLights(const Inputs& inputs);
		void compareObjects(const Inputs& inputs);
		//announced: what the sources were when their last change was reported
		void compareSources(Vector<GILightSource>& announced, const Vector<GILightSource>& sources);
		void compareSource(GILightSource& announced, const GILightSource& source);
		void addSource(const GILightSource& source) { addSphere(vec3(source.position), source.range); }
		void addSphere(const vec3& center, float radius);

		Vector<Sphere, GI_MAX_CHANGES> m_spheres;
		Vector<GILightSource> m_lights;
		Vector<GILightSource> m_announcedLights;
		Vector<GILightSource> m_announcedEmitters;
		GILightSource m_announcedEnvironment;
		//of compareSources
		Vector<GILightSource> m_missingSources;
		Vector<uint32_t> m_unmatchedSources;

		uint64_t m_lastLightVersion;
		uint32_t m_endFrame;
		uint32_t m_newChangeCount;
		bool m_isFirstUpdate;
	};
}
