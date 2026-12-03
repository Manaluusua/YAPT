#ifndef YAPT_SHARED_GFXAPI_H
#define YAPT_SHARED_GFXAPI_H

#include "GfxTypes.h"
#include <Gfx/CommonDefines.h>
#include <stdint.h>

namespace YAPT
{
	//bump when GfxApiTable or a type it passes changes, a backend built against another version refuses to start
	constexpr uint32_t GFX_API_VERSION = 2;

	struct GfxApiTable
	{
#define GFX_API_FUNCTION(returnType, name, parameters, arguments) returnType (*name) parameters;
#include <Gfx/GfxApiFunctions.inl>
#undef GFX_API_FUNCTION
	};
}

//the only symbol a backend dll (GfxDx12.dll, GfxVk.dll) exports, looked up by name after loading it:
//nullptr when the versions or table sizes differ, or the device can't be created
#define YAPT_CREATE_GFX_API_FUNCTION_NAME "yaptCreateGfxApi"
typedef YAPT::GfxApiHandle (*YaptCreateGfxApiFunction)(uint32_t apiVersion, uint32_t tableSize, const YAPT::GfxApiInitConfig& config);
#ifdef GFX_MODULE
extern "C" GFX_MODULE_INTERFACE YAPT::GfxApiHandle yaptCreateGfxApi(uint32_t apiVersion, uint32_t tableSize, const YAPT::GfxApiInitConfig& config);
#endif

namespace YAPT
{
	//every call goes through the table the handle carries, so any module holding a handle can call the backend that created it
	namespace Gfx
	{
		inline GfxApiHandle createGfxApiHandle(YaptCreateGfxApiFunction createFunction, const GfxApiInitConfig& config)
		{
			return createFunction(GFX_API_VERSION, (uint32_t)sizeof(GfxApiTable), config);
		}

#define GFX_API_FUNCTION(returnType, name, parameters, arguments) inline returnType name parameters { return h->api->name arguments; }
#define GFX_API_FUNCTION_CUSTOM(returnType, name, parameters, arguments)
#include <Gfx/GfxApiFunctions.inl>
#undef GFX_API_FUNCTION_CUSTOM
#undef GFX_API_FUNCTION

		inline const TextureDesc& getDesc(GfxApiHandle h, TextureHandle handle)
		{
			return h->api->getTextureDesc(h, handle);
		}
		inline const BufferDesc& getDesc(GfxApiHandle h, BufferHandle handle)
		{
			return h->api->getBufferDesc(h, handle);
		}
		//data is assumed to be: arraySlice * mipCount ie. all mip levels of first array slice, then all mips of second array slice etc.
		inline void uploadTexture(GfxApiHandle h, TextureHandle image, uint32_t arraySliceOffset, uint32_t arraySliceCount, uint32_t mipOffset, uint32_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage = ResourceStateDescription::defaultAfterCopyTextureState())
		{
			return h->api->uploadTexture(h, image, arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, heapType, afterUploadUsage);
		}
		inline void* map(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes)
		{
			return h->api->mapBuffer(h, handle, offsetInBytes, sizeInBytes);
		}
		inline void unmap(GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes)
		{
			return h->api->unmapBuffer(h, handle, offsetInBytes, sizeInBytes);
		}
		inline void* map(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			return h->api->mapTexture(h, handle, arraySliceOffset, mipOffset);
		}
		inline void unmap(GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset)
		{
			return h->api->unmapTexture(h, handle, arraySliceOffset, mipOffset);
		}
		//issues maxDrawCount draws, or min(countBuffer value, maxDrawCount) if countBuffer is given
		inline void drawIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount, uint32_t strideInBytes = sizeof(DrawIndirectArguments), BufferHandle countBuffer = YAPT_NULL_HANDLE, size_t countOffsetInBytes = 0)
		{
			return h->api->drawIndirect(h, buff, argumentBuffer, argumentOffsetInBytes, maxDrawCount, strideInBytes, countBuffer, countOffsetInBytes);
		}
		inline void drawIndexedIndirect(GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount, uint32_t strideInBytes = sizeof(DrawIndexedIndirectArguments), BufferHandle countBuffer = YAPT_NULL_HANDLE, size_t countOffsetInBytes = 0)
		{
			return h->api->drawIndexedIndirect(h, buff, argumentBuffer, argumentOffsetInBytes, maxDrawCount, strideInBytes, countBuffer, countOffsetInBytes);
		}
	}
}

#endif
