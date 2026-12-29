#include <AssetLoader/Impl/CDefaultRendererCacheProvider.h>
#include <AssetLoader/Impl/CAssetLoader.h>
#include <Gfx/GfxBasicTypesUtility.h>
#include <Common/Logger.h>
#include <xxhash.h>
#include <fstream>
#include <Common/Vector.h>
#include <cstring>
#include <atomic>
#include <thread>

namespace
{
	constexpr uint32_t IMAGE_CACHE_FORMAT_VERSION = 1;
	constexpr uint32_t BLOB_CACHE_FORMAT_VERSION = 1;
	constexpr char BLOB_MAGIC[8] = { 'Y', 'A', 'P', 'T', 'B', 'L', 'O', 'B' };
	const char* const METADATA_KEY_CACHE_KEY = "YAPT.cacheKey";
	const char* const METADATA_KEY_CACHE_FORMAT = "YAPT.cacheFormat";

	struct BlobHeader
	{
		char magic[8];
		uint32_t formatVersion;
		uint32_t reserved;
		uint64_t keyLow;
		uint64_t keyHigh;
		uint64_t payloadSize;
		uint64_t payloadHash;
	};

	std::string keyToHex(const YAPT::RendererCacheKey& key)
	{
		char buf[33];
		snprintf(buf, sizeof(buf), "%016llx%016llx", (unsigned long long)key.high, (unsigned long long)key.low);
		return buf;
	}

	class HeapBlob : public YAPT::RendererCacheBlob
	{
	public:
		explicit HeapBlob(YAPT::Vector<uint8_t>&& data) : m_data(std::move(data)) {}
		virtual const void* getData() const override { return m_data.data(); }
		virtual size_t getSize() const override { return m_data.size(); }
		virtual void release() override { delete this; }
	private:
		YAPT::Vector<uint8_t> m_data;
	};

	void removeQuietly(const std::filesystem::path& p)
	{
		std::error_code ec;
		std::filesystem::remove(p, ec);
	}

	std::filesystem::path makeTempPath(const std::filesystem::path& target)
	{
		static std::atomic<uint64_t> counter{ 0 };
		std::filesystem::path tmp = target;
		size_t tid = std::hash<std::thread::id>()(std::this_thread::get_id());
		tmp += "." + std::to_string(tid) + "_" + std::to_string(counter.fetch_add(1)) + ".tmp";
		return tmp;
	}
}

namespace YAPT
{

	CDefaultRendererCacheProvider::CDefaultRendererCacheProvider()
		:m_root(std::filesystem::current_path())
	{

	}
	CDefaultRendererCacheProvider::~CDefaultRendererCacheProvider()
	{

	}

	void CDefaultRendererCacheProvider::setRootDirectory(const char* rootDirectory)
	{
		std::lock_guard<std::mutex> lock(m_rootMutex);
		m_root = (rootDirectory && rootDirectory[0]) ? std::filesystem::path(rootDirectory) : std::filesystem::current_path();
	}

	std::filesystem::path CDefaultRendererCacheProvider::getImagePath(const char* name) const
	{
		std::lock_guard<std::mutex> lock(m_rootMutex);
		std::filesystem::path p = m_root / "luts" / name;
		p += ".ktx2";
		return p;
	}

	std::filesystem::path CDefaultRendererCacheProvider::getBlobPath(const char* category, const RendererCacheKey& key) const
	{
		std::lock_guard<std::mutex> lock(m_rootMutex);
		std::filesystem::path p = m_root / category / keyToHex(key);
		p += ".bin";
		return p;
	}

	bool CDefaultRendererCacheProvider::ensureDirectory(const std::filesystem::path& dir) const
	{
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		if (ec)
		{
			YAPT_LOG_ERROR("Failed to create cache directory %s: %s", dir.string().c_str(), ec.message().c_str());
			return false;
		}
		return true;
	}

	bool CDefaultRendererCacheProvider::loadImage(const char* name, const RendererCacheKey& key, const ImageDefinition& expected, void* dataOut)
	{
		std::lock_guard<std::mutex> lock(m_imageMutex);

		std::filesystem::path path = getImagePath(name);
		std::error_code ec;
		if (!std::filesystem::exists(path, ec))
		{
			return false;
		}

		TextureLoadingContext* context = getAssetLoader()->loadTexture(path.string().c_str());
		if (!context)
		{
			return false;
		}

		bool success = false;
		const TextureLoadInfo& loadInfo = context->getTextureInfo();
		const char* storedKey = context->getMetadata(METADATA_KEY_CACHE_KEY);
		const char* storedFormat = context->getMetadata(METADATA_KEY_CACHE_FORMAT);

		const bool is3D = expected.dimension == ResourceDimension::TEXTURE_3D;
		const uint32_t expectedSlices = is3D ? 1 : expected.depthOrSlices;
		const uint32_t expectedDepth = is3D ? expected.depthOrSlices : 1;

		bool matches = storedKey && keyToHex(key) == storedKey
			&& storedFormat && std::to_string(IMAGE_CACHE_FORMAT_VERSION) == storedFormat
			&& loadInfo.dimension == expected.dimension
			&& loadInfo.format == expected.format
			&& loadInfo.numberOfMips == expected.mips
			&& loadInfo.numberOfSlices == expectedSlices;

		if (matches)
		{
			const SubTextureLoadInfo& top = context->getSubTextureInfo(0, 0);
			matches = top.width == expected.width && top.height == expected.height && top.depth == expectedDepth;
		}

		if (matches)
		{
			const size_t formatSize = getFormatSizeInBytes(loadInfo.format);
			char* currDataPtr = static_cast<char*>(dataOut);
			for (uint32_t slice = 0; slice < expectedSlices; ++slice)
			{
				for (uint32_t mip = 0; mip < expected.mips; ++mip)
				{
					const SubTextureLoadInfo& subTexInfo = context->getSubTextureInfo(mip, slice);
					const size_t tightRowPitch = formatSize * subTexInfo.width;
					for (uint32_t depthSlice = 0; depthSlice < subTexInfo.depth; ++depthSlice)
					{
						const char* src = static_cast<const char*>(context->getData(mip, slice + depthSlice));
						for (uint32_t row = 0; row < subTexInfo.height; ++row)
						{
							memcpy(currDataPtr, src + row * subTexInfo.rowPitch, tightRowPitch);
							currDataPtr += tightRowPitch;
						}
					}
				}
			}
			success = true;
		}

		context->release();
		return success;
	}

	void CDefaultRendererCacheProvider::storeImage(const char* name, const RendererCacheKey& key, const ImageDefinition& def, const void* data)
	{
		std::lock_guard<std::mutex> lock(m_imageMutex);

		std::filesystem::path path = getImagePath(name);
		if (!ensureDirectory(path.parent_path()))
		{
			return;
		}

		const std::string keyHex = keyToHex(key);
		const std::string formatVersion = std::to_string(IMAGE_CACHE_FORMAT_VERSION);
		const char* metadataKeys[] = { METADATA_KEY_CACHE_KEY, METADATA_KEY_CACHE_FORMAT };
		const char* metadataValues[] = { keyHex.c_str(), formatVersion.c_str() };

		TextureStoreInfo info;
		info.width = def.width;
		info.height = def.height;
		info.depth = def.dimension == ResourceDimension::TEXTURE_3D ? def.depthOrSlices : 1;
		info.numberOfSlices = def.dimension != ResourceDimension::TEXTURE_3D ? def.depthOrSlices : 1;
		info.dimension = def.dimension;
		info.format = def.format;
		info.numberOfMips = def.mips;
		info.metadataKeys = metadataKeys;
		info.metadataValues = metadataValues;
		info.metadataCount = 2;

		assert(info.numberOfSlices == 1 && info.numberOfMips == 1); //not implemented yet for multiple slices/mips
		info.dataPtrs = &data;

		std::filesystem::path tmp = makeTempPath(path);
		getAssetLoader()->storeTexture(tmp.string().c_str(), info);

		std::error_code ec;
		std::filesystem::rename(tmp, path, ec);
		if (ec)
		{
			YAPT_LOG_ERROR("Failed to write cached image %s: %s", path.string().c_str(), ec.message().c_str());
			removeQuietly(tmp);
		}
	}

	RendererCacheBlob* CDefaultRendererCacheProvider::loadBlob(const char* category, const RendererCacheKey& key)
	{
		std::filesystem::path path = getBlobPath(category, key);

		std::ifstream file(path, std::ios::binary);
		if (!file)
		{
			return nullptr;
		}

		BlobHeader header;
		bool valid = bool(file.read(reinterpret_cast<char*>(&header), sizeof(header)))
			&& memcmp(header.magic, BLOB_MAGIC, sizeof(BLOB_MAGIC)) == 0
			&& header.formatVersion == BLOB_CACHE_FORMAT_VERSION
			&& header.keyLow == key.low && header.keyHigh == key.high;

		Vector<uint8_t> payload;
		if (valid)
		{
			file.seekg(0, std::ios::end);
			const uint64_t fileSize = uint64_t(file.tellg());
			valid = fileSize == sizeof(header) + header.payloadSize;
			if (valid)
			{
				file.seekg(sizeof(header), std::ios::beg);
				payload.resize(size_t(header.payloadSize));
				valid = payload.empty() || bool(file.read(reinterpret_cast<char*>(payload.data()), payload.size()));
			}
			valid = valid && XXH3_64bits(payload.data(), payload.size()) == header.payloadHash;
		}
		file.close();

		if (!valid)
		{
			YAPT_LOG_WARNING("Discarding invalid cache file %s", path.string().c_str());
			removeQuietly(path);
			return nullptr;
		}

		return new HeapBlob(std::move(payload));
	}

	void CDefaultRendererCacheProvider::storeBlob(const char* category, const RendererCacheKey& key, const void* data, size_t sizeInBytes)
	{
		std::filesystem::path path = getBlobPath(category, key);
		if (!ensureDirectory(path.parent_path()))
		{
			return;
		}

		BlobHeader header = {};
		memcpy(header.magic, BLOB_MAGIC, sizeof(BLOB_MAGIC));
		header.formatVersion = BLOB_CACHE_FORMAT_VERSION;
		header.keyLow = key.low;
		header.keyHigh = key.high;
		header.payloadSize = sizeInBytes;
		header.payloadHash = XXH3_64bits(data, sizeInBytes);

		std::filesystem::path tmp = makeTempPath(path);
		{
			std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(&header), sizeof(header));
			file.write(static_cast<const char*>(data), sizeInBytes);
			if (!file)
			{
				YAPT_LOG_ERROR("Failed to write cache file %s", tmp.string().c_str());
				file.close();
				removeQuietly(tmp);
				return;
			}
		}

		std::error_code ec;
		std::filesystem::rename(tmp, path, ec);
		if (ec)
		{
			removeQuietly(tmp);
		}
	}

}
