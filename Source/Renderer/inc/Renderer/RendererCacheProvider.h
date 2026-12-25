#pragma once

#include <Gfx/GfxBasicTypes.h>
#include <Math/Math.h>
#include <stdint.h>
#include <stddef.h>

namespace YAPT
{
	struct RendererCacheKey
	{
		uint64_t low = 0;
		uint64_t high = 0;

		bool operator==(const RendererCacheKey& other) const { return low == other.low && high == other.high; }
		bool operator!=(const RendererCacheKey& other) const { return !(*this == other); }
	};

	class RendererCacheBlob
	{
	public:
		virtual const void* getData() const = 0;
		virtual size_t getSize() const = 0;
		virtual void release() = 0;
	protected:
		virtual ~RendererCacheBlob() {}
	};

	// Storage backend for the renderer's internal cache. Implementations must be thread-safe.
	class RendererCacheProvider
	{
	public:

		struct ImageDefinition
		{
			ResourceDimension dimension;
			ResourceFormat format;
			uint32_t width;
			uint32_t height;
			uint32_t mips;
			uint32_t depthOrSlices;
		};

		// Succeeds only if the stored image was written with the same key and matches the definition exactly.
		virtual bool loadImage(const char* name, const RendererCacheKey& key, const ImageDefinition& expectedImageDefinition, void* dataOut) = 0;
		virtual void storeImage(const char* name, const RendererCacheKey& key, const ImageDefinition& def, const void* data) = 0;

		// Returns nullptr on a miss. The caller releases the returned blob.
		virtual RendererCacheBlob* loadBlob(const char* category, const RendererCacheKey& key) = 0;
		virtual void storeBlob(const char* category, const RendererCacheKey& key, const void* data, size_t sizeInBytes) = 0;

		virtual ~RendererCacheProvider() {}
	};
}
