#pragma once

#include <Scene/LightObject.h>
#include <Scene/Impl/RefreshQueue.h>
#include <Common/RCObjectPtr.h>

namespace YAPT
{
	class Renderer;

	class CLightObject : public LightObject
	{
	public:
		CLightObject(Renderer* renderer, RefreshQueue<CLightObject>* refreshQueue, LightType type);
		~CLightObject();

		virtual void setType(LightType type) final { m_light->setType(type); }
		virtual LightType getType() const final { return m_light->getType(); }

		virtual void setColor(const vec3p& color) final { m_light->setColor(color); }
		virtual const vec3p& getColor() const final { return m_light->getColor(); }

		virtual void setIntensity(float intensity) final { m_light->setIntensity(intensity); }
		virtual float getIntensity() const final { return m_light->getIntensity(); }

		virtual void setSpotConeAngles(float innerAngle, float outerAngle) final { m_light->setSpotConeAngles(innerAngle, outerAngle); }
		virtual float getSpotInnerAngle() const final { return m_light->getSpotInnerAngle(); }
		virtual float getSpotOuterAngle() const final { return m_light->getSpotOuterAngle(); }

		virtual void setCastShadow(bool castShadow) final { m_light->setCastShadow(castShadow); }
		virtual bool getCastShadow() const final { return m_light->getCastShadow(); }

		void refresh();

	private:
		static void transformChanged(void* ptr);

		RCObjectPtr<RefreshQueue<CLightObject>> m_refreshQueue;
		RCObjectPtr<Light> m_light;
		bool m_pendingRefresh;
		size_t m_refreshSlot; //only valid while m_pendingRefresh is set
	};
}
