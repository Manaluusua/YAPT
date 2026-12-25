#pragma once
#ifdef YAPT_WINDOWS
#include <intrin.h>
#else
#error "Not implemented"
#endif

namespace YAPT
{

    class RCObject
    {
    public:
        RCObject();
        

        void AddRef();
        void Release();
        //a snapshot, only meaningful while no other thread can add or drop references
        long long getReferenceCount() const { return m_referenceCount; }
	protected:
		virtual void allReferencesReleased();
		virtual ~RCObject();
		
    private:

        //not std::atomic, the layout is shared across modules
        volatile long long m_referenceCount;
    };

    inline void RCObject::AddRef()
    {
        _InterlockedIncrement64(&m_referenceCount);
    }
    inline void RCObject::Release()
    {
        if( _InterlockedDecrement64(&m_referenceCount) == 0 )
        {
			allReferencesReleased();
        }
    }

}
