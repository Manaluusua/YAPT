#include <Scene/Impl/CLightObject.h>
#include <Renderer/Renderer.h>

namespace YAPT
{
	CLightObject::CLightObject(Renderer* renderer, RefreshQueue<CLightObject>* refreshQueue, LightType type)
		:m_refreshQueue(refreshQueue),
		m_pendingRefresh(false),
		m_refreshSlot(0)
	{
		m_light = renderer->createLight(type);
		m_light->Release();
		m_light->setTransform(getTransform().getMatrixWS());
		getTransform().setDirtyCallback(CLightObject::transformChanged, this);
	}

	CLightObject::~CLightObject()
	{
		if (m_pendingRefresh)
		{
			m_refreshQueue->cancel(this, m_refreshSlot);
		}
	}

	void CLightObject::transformChanged(void* ptr)
	{
		CLightObject* obj = static_cast<CLightObject*>(ptr);
		if (!obj->m_pendingRefresh)
		{
			obj->m_pendingRefresh = true;
			obj->m_refreshSlot = obj->m_refreshQueue->add(obj);
		}
	}

	void CLightObject::refresh()
	{
		m_light->setTransform(getTransform().getMatrixWS());
		m_pendingRefresh = false;
	}
}
