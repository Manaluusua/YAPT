#ifndef YAPT_SHARED_RENDERRESOURCESPOOL_H
#define YAPT_SHARED_RENDERRESOURCESPOOL_H

#include <Gfx/GfxApi.h>
#include <Renderer/CommonDefines.h>
#include <Common/CommonUtilities.h>
#include <Common/Vector.h>

namespace YAPT
{

	class RenderResourcesPool
	{
		YAPT_NOCOPY(RenderResourcesPool);
	public:
		RENDERER_MODULE_INTERFACE RenderResourcesPool(GfxApiHandle apiHandle);
		RENDERER_MODULE_INTERFACE ~RenderResourcesPool();

		RENDERER_MODULE_INTERFACE TextureHandle requestTexture(const YAPT::TextureDesc& desc,  const char* name = "unnamed texture");
		RENDERER_MODULE_INTERFACE BufferHandle requestBuffer(const YAPT::BufferDesc& desc,const char* name = "unnamed buffer");

		RENDERER_MODULE_INTERFACE TextureHandle requestTexture(const YAPT::TextureDesc& desc, const ResourceStateDescription& initialState, const char* name = "unnamed texture");
		RENDERER_MODULE_INTERFACE BufferHandle requestBuffer(const YAPT::BufferDesc& desc, const ResourceStateDescription& initialState, const char* name = "unnamed buffer");

		//requests between begin and end reuse unclaimed resources with the same name and desc, end destroys the unclaimed ones
		RENDERER_MODULE_INTERFACE void beginGeneration();
		RENDERER_MODULE_INTERFACE void endGeneration();

		RENDERER_MODULE_INTERFACE void deallocate();

		GfxApiHandle getGfxHandle() const { return m_apiHandle; }

	private:
		struct TextureEntry
		{
			TextureHandle handle;
			TextureDesc desc;
			uint64_t nameHash;
			bool claimed;
		};

		struct BufferEntry
		{
			BufferHandle handle;
			BufferDesc desc;
			uint64_t nameHash;
			bool claimed;
		};

		Vector<TextureEntry> m_textures;
		Vector<BufferEntry> m_buffers;

		GfxApiHandle m_apiHandle;
		bool m_inGeneration;

	};
}
#endif
