#include <Renderer/Shared/Utility/DepthPyramidBuilder.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>

namespace YAPT
{
	namespace
	{
		uint32_t largestPowerOfTwoAtMost(uint32_t value)
		{
			uint32_t result = 1;
			while (result * 2 <= value)
			{
				result *= 2;
			}
			return result;
		}
	}

	DepthPyramidBuilder::DepthPyramidBuilder()
		:m_renderer(nullptr),
		m_groupsX(0),
		m_groupsY(0)
	{

	}

	DepthPyramidBuilder::~DepthPyramidBuilder()
	{

	}

	void DepthPyramidBuilder::init(CRenderer* renderer, RenderResourcesPool* pipelineLifetimeResources, Type type)
	{
		m_renderer = renderer;
		m_pass.init(renderer, renderer->getShaderLibrary()->getShaderPipeline(type == Type::NEAREST ? "buildNearestDepthPyramid" : "buildDepthPyramid"));
		m_pass.createPipelineState();
		m_constants.init(pipelineLifetimeResources, "Depth Pyramid Constants");
	}

	void DepthPyramidBuilder::deinit()
	{
		m_pass.deinit();
	}

	uvec2 DepthPyramidBuilder::getPyramidSize(uvec2 depthSize)
	{
		return uvec2(largestPowerOfTwoAtMost(max(depthSize.x, 1u)), largestPowerOfTwoAtMost(max(depthSize.y, 1u)));
	}

	uint32_t DepthPyramidBuilder::getMipCount(uvec2 depthSize)
	{
		uvec2 size = getPyramidSize(depthSize);
		uint32_t mips = 1;
		while ((max(size.x, size.y) >> mips) > 0)
		{
			++mips;
		}
		return min(mips, (uint32_t)DEPTH_PYRAMID_MAX_MIPS);
	}

	void DepthPyramidBuilder::update(TextureViewHandle depth, uvec2 depthSize, TextureHandle pyramid, BufferHandle counter)
	{
		GfxApiHandle gfx = m_renderer->getGfxHandle();
		uvec2 pyramidSize = getPyramidSize(depthSize);
		uint32_t mipCount = getMipCount(depthSize);
		m_groupsX = (pyramidSize.x + DEPTH_PYRAMID_TILE_SIZE - 1) / DEPTH_PYRAMID_TILE_SIZE;
		m_groupsY = (pyramidSize.y + DEPTH_PYRAMID_TILE_SIZE - 1) / DEPTH_PYRAMID_TILE_SIZE;

		Constants* constants = m_constants.getData();
		constants->depthSize = depthSize;
		constants->pyramidSize = pyramidSize;
		constants->depthTexelsPerPyramidTexel = vec2p(vec2(depthSize) / vec2(pyramidSize));
		constants->mipCount = mipCount;
		constants->groupCount = m_groupsX * m_groupsY;
		m_constants.flush();

		//every array element has to be valid, the ones past the last mip repeat it and are never written
		TextureViewHandle mips[DEPTH_PYRAMID_MAX_MIPS];
		for (uint32_t i = 0; i < DEPTH_PYRAMID_MAX_MIPS; ++i)
		{
			TextureViewDesc mipDesc;
			mipDesc.format = ResourceFormat::R32_SFLOAT;
			mipDesc.resourceUsage = RESOURCE_USAGE_STORAGE_TEXTURE;
			mipDesc.dimensions = ResourceDimension::TEXTURE_2D;
			mipDesc.mipOffset = min(i, mipCount - 1);
			mipDesc.mipCount = 1;
			mips[i] = Gfx::getTextureView(gfx, pyramid, mipDesc);
		}

		BufferViewDesc counterDesc;
		counterDesc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		BufferViewHandle counterView = Gfx::getBufferView(gfx, counter, counterDesc);

		DescriptorSetUpdate updates[] = {
			{0, 0, 1, DescriptorPtr(m_constants.getViewPtr())},
			{1, 0, 1, DescriptorPtr(&depth)},
			{3, 0, 1, DescriptorPtr(&counterView)},
			{4, 0, DEPTH_PYRAMID_MAX_MIPS, DescriptorPtr(mips)}
		};
		m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
	}

	void DepthPyramidBuilder::dispatch(CommandBufferHandle commandBuffer)
	{
		m_pass.dispatch(commandBuffer, m_groupsX, m_groupsY, 1);
	}
}
