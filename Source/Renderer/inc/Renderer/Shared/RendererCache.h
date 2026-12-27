#pragma once

#include <Renderer/RendererCacheProvider.h>
#include <Common/CommonUtilities.h>
#include <atomic>
#include <type_traits>
#include <Common/Vector.h>

struct XXH3_state_s;

namespace YAPT
{
	// Bump when the meaning of any cached data changes globally (key layout, payload conventions).
	constexpr uint32_t RENDERER_CACHE_SCHEMA_VERSION = 1;

	class RendererCacheKeyBuilder
	{
	public:
		YAPT_NOCOPY(RendererCacheKeyBuilder);

		RendererCacheKeyBuilder();
		~RendererCacheKeyBuilder();

		RendererCacheKeyBuilder& addBytes(const void* data, size_t sizeInBytes);
		RendererCacheKeyBuilder& addString(const char* str);
		RendererCacheKeyBuilder& addKey(const RendererCacheKey& key);

		template<typename T>
		RendererCacheKeyBuilder& addPod(const T& value)
		{
			static_assert(std::is_trivially_copyable<T>::value, "addPod requires a trivially copyable type");
			return addBytes(&value, sizeof(T));
		}

		RendererCacheKey finalize() const;

	private:
		XXH3_state_s* m_state;
	};

	class RendererCache
	{
	public:
		explicit RendererCache(RendererCacheProvider* provider);
		~RendererCache();

		bool isEnabled() const { return m_provider != nullptr; }

		// The returned key covers the generator key, the name and the full image definition.
		static RendererCacheKey makeImageKey(const char* name, const RendererCacheKey& generatorKey, const RendererCacheProvider::ImageDefinition& def);

		bool loadImage(const char* name, const RendererCacheKey& imageKey, const RendererCacheProvider::ImageDefinition& def, void* dataOut);
		void storeImage(const char* name, const RendererCacheKey& imageKey, const RendererCacheProvider::ImageDefinition& def, const void* data);

		bool loadBlob(const char* category, const RendererCacheKey& key, Vector<uint8_t>& dataOut);
		void storeBlob(const char* category, const RendererCacheKey& key, const void* data, size_t sizeInBytes);

		void logStatistics() const;

	private:
		RendererCacheProvider* m_provider;
		std::atomic<uint32_t> m_hits;
		std::atomic<uint32_t> m_misses;
		std::atomic<uint32_t> m_stores;
	};
}
