#include <Renderer/Shared/Utility/ShaderTableHelper.h>
#include <vector>
#include <Renderer/Shared/CRenderer.h>
namespace YAPT
{
	struct ShaderTableHelper::Impl
	{
		std::vector<uint8_t> m_rayGenExtraData;
		std::vector<uint8_t> m_missExtraData;
		std::vector<uint8_t> m_hitGroupExtraData;

		std::vector<ShaderTableEntry> m_updatedRayGenEntries;
		std::vector<ShaderTableEntry> m_updatedMissEntries;
		std::vector<ShaderTableEntry> m_updatedHitGroupEntries;
	};

	ShaderTableHelper::ShaderTableHelper()
		:m_impl(new Impl),
		m_shaderTableHandle(YAPT_NULL_HANDLE),
		m_numberOfRayGenEntries(0),
		m_numberOfMissEntries(0),
		m_numberOfHitGroupEntries(0)
	{

	}
	ShaderTableHelper::~ShaderTableHelper()
	{

	}

	ShaderTableHelper::ShaderTableHelper(ShaderTableHelper&&) noexcept = default;
	ShaderTableHelper& ShaderTableHelper::operator=(ShaderTableHelper&&) noexcept = default;

	void ShaderTableHelper::init(CRenderer* renderer, RaytracePipelineStateHandle pso, size_t rayGenExtraConstantsSizeInBytes, size_t missExtraConstantsSizeInBytes, size_t hitGroupExtraConstantsSizeInBytes)
	{
		m_renderer = renderer;
		m_pso = pso;
		m_rayGenExtraConstantsSizeInBytes = rayGenExtraConstantsSizeInBytes;
		m_missExtraConstantsSizeInBytes = missExtraConstantsSizeInBytes;
		m_hitGroupExtraConstantsSizeInBytes = hitGroupExtraConstantsSizeInBytes;

	}
	void ShaderTableHelper::deinit()
	{
		if (!m_impl) return;
		if (m_shaderTableHandle != YAPT_NULL_HANDLE)
		{
			Gfx::destroyShaderTable(m_renderer->getGfxHandle(), m_shaderTableHandle);
			m_shaderTableHandle = YAPT_NULL_HANDLE;
		}
	}

	void ShaderTableHelper::resize(size_t rayGenEntries, size_t numberOfMissEntries, size_t numberOfHitgroupEntries)
	{
		if (m_shaderTableHandle != YAPT_NULL_HANDLE)
		{
			Gfx::destroyShaderTable(m_renderer->getGfxHandle(), m_shaderTableHandle);
			m_shaderTableHandle = YAPT_NULL_HANDLE;
		}

		m_numberOfRayGenEntries = rayGenEntries;
		m_numberOfMissEntries = numberOfMissEntries;
		m_numberOfHitGroupEntries = numberOfHitgroupEntries;


		m_impl->m_rayGenExtraData.resize(m_numberOfRayGenEntries * m_rayGenExtraConstantsSizeInBytes);
		m_impl->m_missExtraData.resize(m_numberOfMissEntries * m_missExtraConstantsSizeInBytes);
		m_impl->m_hitGroupExtraData.resize(m_numberOfHitGroupEntries * m_hitGroupExtraConstantsSizeInBytes);

		m_shaderTableHandle = Gfx::createShaderTable(m_renderer->getGfxHandle(), m_pso, m_numberOfRayGenEntries, m_numberOfMissEntries, m_numberOfHitGroupEntries);
	}

	void ShaderTableHelper::flush()
	{
		Gfx::setShaderTableEntries(m_renderer->getGfxHandle(), m_shaderTableHandle, m_impl->m_updatedRayGenEntries.data(), m_impl->m_updatedRayGenEntries.size(),
			m_impl->m_updatedMissEntries.data(), m_impl->m_updatedMissEntries.size(),
			m_impl->m_updatedHitGroupEntries.data(), m_impl->m_updatedHitGroupEntries.size());

		m_impl->m_updatedRayGenEntries.clear();
		m_impl->m_updatedMissEntries.clear();
		m_impl->m_updatedHitGroupEntries.clear();
	}


	ShaderTableEntry* ShaderTableHelper::appendRayGenUpdate()
	{
		m_impl->m_updatedRayGenEntries.resize(m_impl->m_updatedRayGenEntries.size() + 1);
		size_t index = m_impl->m_updatedRayGenEntries.size() - 1;
		assert(index < m_numberOfRayGenEntries);
		m_impl->m_updatedRayGenEntries[index].shaderTableExtraData = m_impl->m_rayGenExtraData.data() + index * m_rayGenExtraConstantsSizeInBytes;
		return &m_impl->m_updatedRayGenEntries[index];
	}
	ShaderTableEntry* ShaderTableHelper::appendMissShaderUpdate()
	{
		m_impl->m_updatedMissEntries.resize(m_impl->m_updatedMissEntries.size() + 1);
		size_t index = m_impl->m_updatedMissEntries.size() - 1;
		assert(index < m_numberOfMissEntries);
		m_impl->m_updatedMissEntries[index].shaderTableExtraData = m_impl->m_missExtraData.data() + index * m_missExtraConstantsSizeInBytes;
		return &m_impl->m_updatedMissEntries[index];
	}
	ShaderTableEntry* ShaderTableHelper::appendHitGroupUpdate()
	{
		m_impl->m_updatedHitGroupEntries.resize(m_impl->m_updatedHitGroupEntries.size() + 1);
		size_t index = m_impl->m_updatedHitGroupEntries.size() - 1;
		assert(index < m_numberOfHitGroupEntries);
		m_impl->m_updatedHitGroupEntries[index].shaderTableExtraData = m_impl->m_hitGroupExtraData.data() + index * m_hitGroupExtraConstantsSizeInBytes;
		return &m_impl->m_updatedHitGroupEntries[index];
	}

}