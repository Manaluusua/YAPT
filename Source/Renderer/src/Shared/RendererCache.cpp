#include <Renderer/Shared/RendererCache.h>
#include <Common/Logger.h>
#include <xxhash.h>
#include <cstring>

namespace YAPT
{
	RendererCacheKeyBuilder::RendererCacheKeyBuilder()
		:m_state(XXH3_createState())
	{
		XXH3_128bits_reset_withSeed(m_state, 0);
		addPod(RENDERER_CACHE_SCHEMA_VERSION);
	}

	RendererCacheKeyBuilder::~RendererCacheKeyBuilder()
	{
		XXH3_freeState(m_state);
	}

	RendererCacheKeyBuilder& RendererCacheKeyBuilder::addBytes(const void* data, size_t sizeInBytes)
	{
		XXH3_128bits_update(m_state, data, sizeInBytes);
		return *this;
	}

	RendererCacheKeyBuilder& RendererCacheKeyBuilder::addString(const char* str)
	{
		const uint64_t len = str ? strlen(str) : 0;
		addPod(len);
		return addBytes(str, size_t(len));
	}

	RendererCacheKeyBuilder& RendererCacheKeyBuilder::addKey(const RendererCacheKey& key)
	{
		addPod(key.low);
		return addPod(key.high);
	}

	RendererCacheKey RendererCacheKeyBuilder::finalize() const
	{
		XXH128_hash_t h = XXH3_128bits_digest(m_state);
		RendererCacheKey key;
		key.low = h.low64;
		key.high = h.high64;
		return key;
	}

	RendererCache::RendererCache(RendererCacheProvider* provider)
		:m_provider(provider),
		m_hits(0),
		m_misses(0),
		m_stores(0)
	{

	}

	RendererCache::~RendererCache()
	{

	}

	RendererCacheKey RendererCache::makeImageKey(const char* name, const RendererCacheKey& generatorKey, const RendererCacheProvider::ImageDefinition& def)
	{
		RendererCacheKeyBuilder kb;
		kb.addString("image")
			.addString(name)
			.addKey(generatorKey)
			.addPod(uint32_t(def.dimension))
			.addPod(uint32_t(def.format))
			.addPod(def.width)
			.addPod(def.height)
			.addPod(def.mips)
			.addPod(def.depthOrSlices);
		return kb.finalize();
	}

	bool RendererCache::loadImage(const char* name, const RendererCacheKey& imageKey, const RendererCacheProvider::ImageDefinition& def, void* dataOut)
	{
		if (!m_provider)
		{
			return false;
		}
		bool success = m_provider->loadImage(name, imageKey, def, dataOut);
		(success ? m_hits : m_misses).fetch_add(1);
		if (!success)
		{
			YAPT_LOG_DEBUG("Renderer cache miss for image %s", name);
		}
		return success;
	}

	void RendererCache::storeImage(const char* name, const RendererCacheKey& imageKey, const RendererCacheProvider::ImageDefinition& def, const void* data)
	{
		if (!m_provider)
		{
			return;
		}
		m_provider->storeImage(name, imageKey, def, data);
		m_stores.fetch_add(1);
	}

	bool RendererCache::loadBlob(const char* category, const RendererCacheKey& key, std::vector<uint8_t>& dataOut)
	{
		if (!m_provider)
		{
			return false;
		}

		RendererCacheBlob* blob = m_provider->loadBlob(category, key);
		if (!blob)
		{
			m_misses.fetch_add(1);
			return false;
		}

		const uint8_t* data = static_cast<const uint8_t*>(blob->getData());
		dataOut.assign(data, data + blob->getSize());
		blob->release();
		m_hits.fetch_add(1);
		return true;
	}

	void RendererCache::storeBlob(const char* category, const RendererCacheKey& key, const void* data, size_t sizeInBytes)
	{
		if (!m_provider)
		{
			return;
		}
		m_provider->storeBlob(category, key, data, sizeInBytes);
		m_stores.fetch_add(1);
	}

	void RendererCache::logStatistics() const
	{
		YAPT_LOG_DEBUG("Renderer cache: %u hits, %u misses, %u stores", m_hits.load(), m_misses.load(), m_stores.load());
	}
}
