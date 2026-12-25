#pragma once

#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Renderer/Shared/Utility/MultipleScatterLUT.h>
#include <Renderer/Shared/Utility/SpectralUtility.h>

namespace YAPT
{
    class CRenderer;
    enum class DefaultSamplerType
    {
        LINEAR_REPEAT,
        NEAREST_REPEAT,
        LINEAR_CLAMP,
        NEAREST_CLAMP,
        ANISOTROPIC_REPEAT
    };

    enum class DefaultBufferType
    {
        FULLSCREEN_PRIMITIVE_INDICES,
        FULLSCREEN_PRIMITIVE_POS,
        FULLSCREEN_PRIMITIVE_POS_UV
    };

    enum class DefaultTextureType
    {
        BLACK,
        WHITE,
        NOISE
    };

	class CoreRenderResourcesUtility
	{
    public:
        RENDERER_MODULE_INTERFACE CoreRenderResourcesUtility(CRenderer* renderer);
        RENDERER_MODULE_INTERFACE ~CoreRenderResourcesUtility();

        RENDERER_MODULE_INTERFACE SamplerHandle getDefaultSampler(DefaultSamplerType type) const;
        RENDERER_MODULE_INTERFACE BufferViewHandle getDefaultBufferView(DefaultBufferType type) const;
        RENDERER_MODULE_INTERFACE TextureViewHandle getDefaultTextureView(DefaultTextureType type) const;

        RENDERER_MODULE_INTERFACE const VertexBufferDefinition* getDefaultVertexBufferDefinition(DefaultBufferType type) const;

        MultiScatteringLUTs& getMultiScatteringLUTs() { return m_multiScatteringLUTs; }
        SpectralUtility& getSpectralUtility() { return m_specUtility; }
    private:

        struct BufferHandleAndView
        {
            BufferHandle buffer;
            BufferViewHandle bufferView;
        };

        struct TextureHandleAndView
        {
            TextureHandle texture;
            TextureViewHandle textureView;
        };


        RENDERER_MODULE_INTERFACE void initialize();
        RENDERER_MODULE_INTERFACE void deinitialize();

        RENDERER_MODULE_INTERFACE void createBuffers();
        RENDERER_MODULE_INTERFACE void createTextures();
        RENDERER_MODULE_INTERFACE void createSamplers();

        RENDERER_MODULE_INTERFACE void createBufferViews();
        RENDERER_MODULE_INTERFACE void createTextureViews();

        RENDERER_MODULE_INTERFACE void uploadBuffers();
        RENDERER_MODULE_INTERFACE void uploadTextures();

        RENDERER_MODULE_INTERFACE void unloadSamplers();
        MultiScatteringLUTs m_multiScatteringLUTs;
        SpectralUtility m_specUtility;

        CRenderer* m_renderer;
        GfxApiHandle m_gfx;
        

        BufferHandleAndView m_fullscreenPrimVertexBufferPos;
        BufferHandleAndView m_fullscreenPrimVertexBufferPosUv;
        BufferHandleAndView m_fullscreenPrimIndexBuffer;

        TextureHandleAndView m_blackTex;
        TextureHandleAndView m_whiteTex;
        TextureHandleAndView m_noiseTex;

        SamplerHandle m_linearSamplerRepeat;
        SamplerHandle m_nearestSamplerRepeat;
        SamplerHandle m_linearSamplerClamp;
        SamplerHandle m_nearestSamplerClamp;
        SamplerHandle m_anisotropicSamplerRepeat;

        RenderResourcesPool m_postProcessPool;

        
       
	};
}
