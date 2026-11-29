#pragma once
#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Math/Math.h>
#include <Renderer/Shared/Utility/SpectralData.h>
#include <Renderer/RendererCacheProvider.h>
namespace YAPT
{
	class CRenderer;
	class SpectralUtility
	{
	public:
		enum class ColorSpace
		{
			SRGB,
			REC2020
		};

		RENDERER_MODULE_INTERFACE SpectralUtility();
		RENDERER_MODULE_INTERFACE ~SpectralUtility();

		RENDERER_MODULE_INTERFACE void initializeLUTStorage(CRenderer* r, RenderResourcesPool& pool);
		RENDERER_MODULE_INTERFACE void initializeLUTContents();

		
		TextureViewHandle getXYZColorMatchingLUT() { return m_cieXYZColorMatchingLUT.textureView; }
		TextureViewHandle getD65IlluminantLUT() { return m_d65IlluminantLUT.textureView; }
		TextureViewHandle getSRGBToSPDLUT() { return m_srgbToSPDLUT.textureView; }
		TextureViewHandle getREC2020ToSPDLUT() { return m_rec2020ToSPDLUT.textureView; }

		static constexpr uint32_t getCIELUTMinLambda()
		{
			return CIE_LUT_LAMBDA_MIN;
		}

		static constexpr uint32_t getCIELUTMaxLambda()
		{
			return CIE_LUT_LAMBDA_MAX;
		}


		static constexpr uint32_t getCIELUTSampleCount()
		{
			return CIE_LUT_RESOLUTION;
		}

		
		RENDERER_MODULE_INTERFACE static void generateSampleLambdas(float rand, size_t sampleCount, float* lambdaOut, float* pdfOut, float lambdaMin, float lambdaMax);

	private:

		RENDERER_MODULE_INTERFACE bool loadRGBToSPDLUT(vec3p* lutData, ColorSpace s);
		RENDERER_MODULE_INTERFACE void storeRGBToSPDLUT(vec3p* lutData, ColorSpace s);
		RENDERER_MODULE_INTERFACE void calculateRGBToSPDLUT(vec3p* lutData, ColorSpace s, bool printError);

		RENDERER_MODULE_INTERFACE uint32_t getResolution(ColorSpace s);

		RENDERER_MODULE_INTERFACE RendererCacheProvider::ImageDefinition getRGBToSPDDefinition(ColorSpace s);
		RENDERER_MODULE_INTERFACE RendererCacheKey getRGBToSPDKey(ColorSpace s);

		RENDERER_MODULE_INTERFACE const char* getFilename(ColorSpace s);

		struct TextureHandleAndView
		{
			TextureHandle texture;
			TextureViewHandle textureView;
		};
		TextureHandleAndView m_cieXYZColorMatchingLUT;
		TextureHandleAndView m_d65IlluminantLUT;
		TextureHandleAndView m_srgbToSPDLUT;
		TextureHandleAndView m_rec2020ToSPDLUT;


		CRenderer* m_renderer;
	};



}