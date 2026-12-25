#pragma once

#include <Gfx/GfxApi.h>
#include <Renderer/CommonDefines.h>
#include <Common/Vector.h>
#include <Common/CommonUtilities.h>

namespace YAPT
{
	class CRenderer;
	class ShaderTableHelper
	{
	public:
		RENDERER_MODULE_INTERFACE ShaderTableHelper();
		RENDERER_MODULE_INTERFACE ~ShaderTableHelper();
		YAPT_NOCOPY(ShaderTableHelper);

		RENDERER_MODULE_INTERFACE void init(CRenderer* renderer, RaytracePipelineStateHandle pso, size_t rayGenExtraConstantsSizeInBytes, size_t missExtraConstantsSizeInBytes, size_t hitGroupExtraConstantsSizeInBytes);
		RENDERER_MODULE_INTERFACE void deinit();

		RENDERER_MODULE_INTERFACE void resize(size_t rayGenEntries, size_t numberOfMissEntries, size_t numberOfHitgroupEntries);

		ShaderTableHandle getShaderTable() const { return m_shaderTableHandle; }
		RENDERER_MODULE_INTERFACE ShaderTableEntry* appendRayGenUpdate();
		RENDERER_MODULE_INTERFACE ShaderTableEntry* appendMissShaderUpdate();
		RENDERER_MODULE_INTERFACE ShaderTableEntry* appendHitGroupUpdate();

		size_t getNumberOfRayGenEntries() const { return m_numberOfRayGenEntries; }
		size_t getNumberOfMissEntries() const { return m_numberOfMissEntries; }
		size_t getNumberOfHitGroupEntries() const { return m_numberOfHitGroupEntries; }

		RENDERER_MODULE_INTERFACE void flush();

	private:
		CRenderer* m_renderer;
		RaytracePipelineStateHandle m_pso;
		ShaderTableHandle m_shaderTableHandle;
		size_t m_numberOfRayGenEntries;
		size_t m_numberOfMissEntries;
		size_t m_numberOfHitGroupEntries;

		size_t m_rayGenExtraConstantsSizeInBytes;
		size_t m_missExtraConstantsSizeInBytes;
		size_t m_hitGroupExtraConstantsSizeInBytes;

		Vector<uint8_t> m_rayGenExtraData;
		Vector<uint8_t> m_missExtraData;
		Vector<uint8_t> m_hitGroupExtraData;

		Vector<ShaderTableEntry> m_updatedRayGenEntries;
		Vector<ShaderTableEntry> m_updatedMissEntries;
		Vector<ShaderTableEntry> m_updatedHitGroupEntries;
	};

}
