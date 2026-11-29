#pragma once

#include <Gfx/GfxHandles.h>

namespace YAPT
{
	//maps a public opaque handle to the backend type it carries; specialized by each backend with YAPT_GFX_NATIVE_HANDLE
	template<typename Handle>
	struct NativeHandle;

	template<typename Handle>
	inline typename NativeHandle<Handle>::Type native(Handle h)
	{
		return (typename NativeHandle<Handle>::Type)h;
	}

	template<typename Handle>
	inline typename NativeHandle<Handle>::Type* nativeArray(Handle* h)
	{
		return (typename NativeHandle<Handle>::Type*)h;
	}

	template<typename Handle>
	inline const typename NativeHandle<Handle>::Type* nativeArray(const Handle* h)
	{
		return (const typename NativeHandle<Handle>::Type*)h;
	}

	template<typename Handle>
	inline Handle toHandle(typename NativeHandle<Handle>::Type n)
	{
		return (Handle)n;
	}

	template<typename Handle>
	inline Handle* toHandleArray(typename NativeHandle<Handle>::Type* n)
	{
		return (Handle*)n;
	}
}

#define YAPT_GFX_NATIVE_HANDLE(HandleType, NativeType) \
	template<> struct NativeHandle<HandleType> { typedef NativeType Type; }; \
	static_assert(sizeof(NativeType) == sizeof(HandleType), #NativeType " must be pointer sized to be carried by " #HandleType);
