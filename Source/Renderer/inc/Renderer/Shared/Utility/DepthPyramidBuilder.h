#ifndef YAPT_SHARED_DEPTHPYRAMIDBUILDER_H
#define YAPT_SHARED_DEPTHPYRAMIDBUILDER_H

#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Math/Math.h>
#include <cullingTypes.h>

namespace YAPT
{
	class CRenderer;
	class RenderResourcesPool;

	//builds a depth pyramid (R32 float, see culling/depthPyramid.comp) from a depth texture in one dispatch.
	//Mip 0 is the largest power of two at most the depth size. The counter buffer (CULL_ENTRY_COUNT_SIZE_IN_BYTES,
	//starting at zero) is reset by every build, builds of the same pyramid can share it.
	class DepthPyramidBuilder
	{
	public:
		enum class Type
		{
			FARTHEST,
			NEAREST //a texel also covers the depth texels next to its own ones
		};

		RENDERER_MODULE_INTERFACE DepthPyramidBuilder();
		RENDERER_MODULE_INTERFACE ~DepthPyramidBuilder();
		YAPT_NOCOPY(DepthPyramidBuilder);

		RENDERER_MODULE_INTERFACE void init(CRenderer* renderer, RenderResourcesPool* pipelineLifetimeResources, Type type);
		RENDERER_MODULE_INTERFACE void deinit();

		RENDERER_MODULE_INTERFACE static uvec2 getPyramidSize(uvec2 depthSize);
		RENDERER_MODULE_INTERFACE static uint32_t getMipCount(uvec2 depthSize);

		//from a stage's update, pyramid has getMipCount(depthSize) mips
		RENDERER_MODULE_INTERFACE void update(TextureViewHandle depth, uvec2 depthSize, TextureHandle pyramid, BufferHandle counter);
		RENDERER_MODULE_INTERFACE void dispatch(CommandBufferHandle commandBuffer);

	private:

		struct Constants
		{
			uvec2p depthSize;
			uvec2p pyramidSize;
			vec2p depthTexelsPerPyramidTexel;
			uint32_t mipCount;
			uint32_t groupCount;
		};

		CRenderer* m_renderer;
		PostProcessComputePassUtility m_pass;
		FixedSizeGpuBufferHelper<Constants> m_constants;
		uint32_t m_groupsX;
		uint32_t m_groupsY;
	};
}
#endif
