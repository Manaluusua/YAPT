#pragma once

#include <Common/RCObject.h>
#include <cassert>
#include <Common/Vector.h>

namespace YAPT
{
	//objects to refresh in the next scene update. Shared by the scene and its objects, either can go first
	template<typename T>
	class RefreshQueue : public RCObject
	{
	public:
		RefreshQueue()
		{
			m_objects.reserve(256);
		}

		//returns the slot to pass to cancel, valid until the next refreshAll
		size_t add(T* object)
		{
			m_objects.push_back(object);
			return m_objects.size() - 1;
		}

		void cancel(T* object, size_t slot)
		{
			assert(m_objects[slot] == object);
			m_objects[slot] = nullptr;
		}

		void refreshAll()
		{
			for (T* object : m_objects)
			{
				if (object)
				{
					object->refresh();
				}
			}
			m_objects.clear();
		}

	private:
		Vector<T*> m_objects; //canceled slots are null
	};
}
