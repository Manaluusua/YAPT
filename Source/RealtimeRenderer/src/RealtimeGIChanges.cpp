#include <RealtimeRenderer/RealtimeGIChanges.h>
#include <RealtimeRenderer/RealtimeLightData.h>
#include <RealtimeRenderer/RealtimeLightTree.h>
#include <Renderer/Shared/LightManager.h>
#include <Common/Profiler.h>
#include <algorithm>

namespace YAPT
{
	namespace
	{
		//Smaller changes are not reported until they add up, otherwise a light that changes slowly would keep its surroundings noisy all the time
		const float MIN_COLOR_CHANGE = 0.02f; //relative
		const float MIN_TURN_COSINE = 0.99985f; //1 degree
		const float MIN_MOVEMENT = 0.01f; //relative to the range
		const float MAX_IGNORED_MOVEMENT = 0.1f; //in meters, for bright lights close to a surface

		//an object changes the light around it up to this many times its radius
		const float OBJECT_RANGE = 4.f;
		//With more in one frame, the light changes everywhere. Merging them would take too long
		const uint32_t MAX_NEW_CHANGES = 1024;
		//a sphere takes the place of two if it isn't larger than the smaller one by more than this
		const float MAX_MERGED_GROWTH = 1.25f;

		float maxComponent(const vec3& v)
		{
			return glm::max(v.x, glm::max(v.y, v.z));
		}

		bool isBefore(const GILightSource& a, const GILightSource& b)
		{
			return a.id < b.id;
		}
	}

	RealtimeGIChanges::RealtimeGIChanges()
		:m_announcedEnvironment{},
		m_lastLightVersion(0),
		m_endFrame(0),
		m_newChangeCount(0),
		m_isFirstUpdate(true)
	{

	}

	void RealtimeGIChanges::update(const Inputs& inputs)
	{
		YAPT_PROFILE_FUNCTION();
		m_newChangeCount = 0;
		m_endFrame = inputs.frame + inputs.durationInFrames;
		size_t activeCount = 0;
		for (const Sphere& sphere : m_spheres)
		{
			if (sphere.endFrame > inputs.frame)
			{
				m_spheres[activeCount++] = sphere;
			}
		}
		m_spheres.resize(activeCount);

		compareLights(inputs);
		const Vector<GILightSource>& emitters = inputs.lightTree->getEmitterSources();
		if (m_isFirstUpdate || inputs.lightTree->haveAllEmittersChanged())
		{
			compareSources(m_announcedEmitters, emitters);
		}
		else
		{
			for (uint32_t emitter : inputs.lightTree->getChangedEmitters())
			{
				compareSource(m_announcedEmitters[emitter], emitters[emitter]);
			}
		}
		compareSource(m_announcedEnvironment, inputs.environment);
		compareObjects(inputs);
		if (m_newChangeCount > MAX_NEW_CHANGES)
		{
			m_spheres.clear();
			m_spheres.push_back({ vec3(0.f), EVERYWHERE, m_endFrame });
		}

		if (m_isFirstUpdate)
		{
			m_spheres.clear();
			m_newChangeCount = 0;
			m_isFirstUpdate = false;
		}
	}

	void RealtimeGIChanges::compareLights(const Inputs& inputs)
	{
		if (!m_isFirstUpdate && inputs.lightData->getVersion() == m_lastLightVersion)
		{
			return;
		}
		m_lastLightVersion = inputs.lightData->getVersion();
		const PunctualLightParameters* lights = inputs.lights->getAllPunctualLights();
		m_lights.resize(inputs.lights->getPunctualLightCount());
		for (size_t i = 0; i < m_lights.size(); ++i)
		{
			const PunctualLightParameters& light = lights[i];
			GILightSource& source = m_lights[i];
			source.id = light.lightId;
			source.position = light.positionWS;
			source.range = light.type != LightType::DIRECTIONAL ? inputs.lightData->getLightRange(light) : maxComponent(vec3(light.intensity)) > 0.f ? EVERYWHERE : 0.f;
			source.color = light.intensity;
			source.axes[0] = light.directionWS;
			source.axes[1] = light.directionWS;
			source.properties = uint32_t(light.type) | (light.castShadow != 0 ? 0x80u : 0u);
			if (light.type == LightType::SPOT)
			{
				source.properties |= (uint32_t(light.cosInnerAngle * 127.f + 128.f) << 8) | (uint32_t(light.cosOuterAngle * 127.f + 128.f) << 16);
			}
			else if (light.type == LightType::POINT)
			{
				source.axes[0] = source.axes[1] = vec3p(1.f, 0.f, 0.f);
			}
		}
		compareSources(m_announcedLights, m_lights);
	}

	void RealtimeGIChanges::compareObjects(const Inputs& inputs)
	{
		for (size_t i = 0; i < inputs.objectCount; ++i)
		{
			AABB bounds = inputs.objectBounds[i];
			addSphere(bounds.center(), OBJECT_RANGE * bounds.radius());
		}
	}

	//The same source usually has the same index as before, only the others are looked up by their id
	void RealtimeGIChanges::compareSources(Vector<GILightSource>& announced, const Vector<GILightSource>& sources)
	{
		m_missingSources.clear();
		m_unmatchedSources.clear();
		for (size_t i = 0; i < glm::max(announced.size(), sources.size()); ++i)
		{
			if (i < announced.size() && i < sources.size() && announced[i].id == sources[i].id)
			{
				compareSource(announced[i], sources[i]);
				continue;
			}
			if (i < announced.size())
			{
				m_missingSources.push_back(announced[i]);
			}
			if (i < sources.size())
			{
				m_unmatchedSources.push_back(uint32_t(i));
			}
		}

		announced.resize(sources.size());
		std::sort(m_missingSources.begin(), m_missingSources.end(), isBefore);
		for (uint32_t i : m_unmatchedSources)
		{
			GILightSource* found = std::lower_bound(m_missingSources.begin(), m_missingSources.end(), sources[i], isBefore);
			if (found != m_missingSources.end() && found->id == sources[i].id)
			{
				announced[i] = *found;
				found->range = 0.f;
				compareSource(announced[i], sources[i]);
			}
			else
			{
				addSource(sources[i]);
				announced[i] = sources[i];
			}
		}
		for (const GILightSource& destroyed : m_missingSources)
		{
			addSource(destroyed);
		}
	}

	void RealtimeGIChanges::compareSource(GILightSource& announced, const GILightSource& source)
	{
		if (hasChanged(announced, source))
		{
			addSource(announced);
			addSource(source);
			announced = source;
		}
	}

	bool RealtimeGIChanges::hasChanged(const GILightSource& a, const GILightSource& b)
	{
		const vec3 colorA = vec3(a.color);
		const vec3 colorB = vec3(b.color);
		const float range = glm::max(a.range, b.range);
		return a.properties != b.properties
			|| maxComponent(glm::abs(colorA - colorB)) > MIN_COLOR_CHANGE * glm::max(maxComponent(colorA), maxComponent(colorB))
			|| glm::abs(a.range - b.range) > MIN_COLOR_CHANGE * range
			|| glm::distance(vec3(a.position), vec3(b.position)) > glm::min(MIN_MOVEMENT * range, MAX_IGNORED_MOVEMENT)
			|| glm::dot(vec3(a.axes[0]), vec3(b.axes[0])) < MIN_TURN_COSINE
			|| glm::dot(vec3(a.axes[1]), vec3(b.axes[1])) < MIN_TURN_COSINE;
	}

	RealtimeGIChanges::Sphere RealtimeGIChanges::enclose(const Sphere& a, const Sphere& b)
	{
		const Sphere& large = a.radius >= b.radius ? a : b;
		const Sphere& small = a.radius >= b.radius ? b : a;
		const vec3 toSmall = small.center - large.center;
		const float distance = glm::length(toSmall);
		Sphere result = large;
		result.endFrame = glm::max(a.endFrame, b.endFrame);
		if (distance + small.radius > large.radius)
		{
			result.radius = 0.5f * (distance + small.radius + large.radius);
			result.center += toSmall * ((result.radius - large.radius) / distance);
		}
		return result;
	}

	void RealtimeGIChanges::addSphere(const vec3& center, float radius)
	{
		if (radius <= 0.f || m_isFirstUpdate)
		{
			return;
		}
		if (++m_newChangeCount > MAX_NEW_CHANGES)
		{
			return;
		}
		const Sphere sphere = { center, radius, m_endFrame };
		Sphere smallest = {};
		size_t smallestIndex = m_spheres.size();
		for (size_t i = 0; i < m_spheres.size(); ++i)
		{
			const Sphere merged = enclose(m_spheres[i], sphere);
			if (merged.radius <= MAX_MERGED_GROWTH * glm::min(m_spheres[i].radius, radius))
			{
				m_spheres[i] = merged;
				return;
			}
			if (smallestIndex == m_spheres.size() || merged.radius < smallest.radius)
			{
				smallest = merged;
				smallestIndex = i;
			}
		}
		if (m_spheres.size() < GI_MAX_CHANGES)
		{
			m_spheres.push_back(sphere);
		}
		else
		{
			m_spheres[smallestIndex] = smallest;
		}
	}
}
