#pragma once
#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Math/Math.h>

namespace YAPT
{
	class CRenderer;
	class MultiScatteringLUTs
	{
	public:
		RENDERER_MODULE_INTERFACE MultiScatteringLUTs();
		RENDERER_MODULE_INTERFACE ~MultiScatteringLUTs();

		RENDERER_MODULE_INTERFACE void initializeLUTStorage(CRenderer* r, RenderResourcesPool& pool);
		RENDERER_MODULE_INTERFACE void initializeLUTContents();

		TextureViewHandle getSingleScatterDirectionalAlbedoNoFresnel() { return m_ssDirAlbedoNoFresnelLUT.textureView; }
		TextureViewHandle getSingleScatterAverageDirectionalAlbedoNoFresnel() { return m_ssAvgDirAlbedoNoFresnelLUT.textureView; }

		TextureViewHandle getSingleAndMultiScatterDirectionalAlbedo() { return m_ssmsDirAlbedoLUT.textureView; }
		TextureViewHandle getSingleAndMultiScatterAverageDirectionalAlbedo() { return m_ssmsAvgDirAlbedoLUT.textureView; }

		TextureViewHandle getDirectionalAlbedoSheen() { return m_dirAlbedoSheen.textureView; }

		TextureViewHandle getSingleScatterDirectionalAlbedoTranslucentToDenser() { return m_ssDirAlbedoTranslucentToDenserLUT.textureView; }
		TextureViewHandle getSingleScatterDirectionalAlbedoTranslucentToLighter() { return m_ssDirAlbedoTranslucentToLighterLUT.textureView; }
		TextureViewHandle getSingleScatterAverageAlbedoTranslucentToDenser() { return m_ssAvgAlbedoTranslucentToDenserLUT.textureView; }
		TextureViewHandle getSingleScatterAverageAlbedoTranslucentToLighter() { return m_ssAvgAlbedoTranslucentToLighterLUT.textureView; }
	private:
		struct TextureHandleAndView
		{
			TextureHandle texture;
			TextureViewHandle textureView;
		};

		RENDERER_MODULE_INTERFACE void generateSingleScatterAlbedoLUTs(float* directionalAlbedoOUT, float* avgAlbedoOUT);
		RENDERER_MODULE_INTERFACE void generateMultiScatterAlbedoLUTs(const float* directionalAlbedo,const float* avgAlbedo, float* directionalMultiScatterAlbedoOUT, float* avgMultiScatterAlbedoOUT);
		RENDERER_MODULE_INTERFACE void generateTranslucentScatterAlbedoLUTs(float* directionalTranslucentScatterAlbedoDenserOUT, float* directionalTranslucentScatterAlbedoLighterOUT,
			float* avgTranslucentScatterAlbedoDenserOUT, float* avgTranslucentScatterAlbedoLighterOUT);

		RENDERER_MODULE_INTERFACE void generateDirectionalAlbedoSheenLUT(float* directionalAlbedoOUT);

		TextureHandleAndView m_ssDirAlbedoNoFresnelLUT;
		TextureHandleAndView m_ssAvgDirAlbedoNoFresnelLUT;

		TextureHandleAndView m_ssmsDirAlbedoLUT;
		TextureHandleAndView m_ssmsAvgDirAlbedoLUT;
		
		TextureHandleAndView m_dirAlbedoSheen;

		TextureHandleAndView m_ssDirAlbedoTranslucentToDenserLUT;
		TextureHandleAndView m_ssDirAlbedoTranslucentToLighterLUT;
		TextureHandleAndView m_ssAvgAlbedoTranslucentToDenserLUT;
		TextureHandleAndView m_ssAvgAlbedoTranslucentToLighterLUT;

		CRenderer* m_renderer;
	};
	

	
}