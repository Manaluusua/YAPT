#pragma once

#include <Renderer/RendererCacheProvider.h>
#include <AssetLoader/AssetLoader.h>
#include <filesystem>
#include <mutex>
#include <string>

namespace YAPT
{
	class CDefaultRendererCacheProvider : public RendererCacheProvider
	{
	public:
		CDefaultRendererCacheProvider();
		~CDefaultRendererCacheProvider();

		void setRootDirectory(const char* rootDirectory);

		virtual bool loadImage(const char* name, const RendererCacheKey& key, const ImageDefinition& expectedImageDefinition, void* dataOut) override;
		virtual void storeImage(const char* name, const RendererCacheKey& key, const ImageDefinition& def, const void* data) override;

		virtual RendererCacheBlob* loadBlob(const char* category, const RendererCacheKey& key) override;
		virtual void storeBlob(const char* category, const RendererCacheKey& key, const void* data, size_t sizeInBytes) override;

	private:
		std::filesystem::path getImagePath(const char* name) const;
		std::filesystem::path getBlobPath(const char* category, const RendererCacheKey& key) const;
		bool ensureDirectory(const std::filesystem::path& dir) const;

		std::filesystem::path m_root;
		std::mutex m_imageMutex;
		mutable std::mutex m_rootMutex;
	};
}
