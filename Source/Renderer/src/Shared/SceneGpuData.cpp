#include <Renderer/Shared/SceneGpuData.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SkinningPass.h>
#include <Gfx/GfxApi.h>
#include <Common/Profiler.h>

namespace YAPT
{
	SceneGpuData::SceneGpuData()
		:m_renderer(nullptr),
		m_skinning(nullptr),
		m_accelerationStructureCommands(YAPT_NULL_HANDLE),
		m_accelerationStructuresRequested(false),
		m_accelerationStructuresUsed(false)
	{
	}

	SceneGpuData::~SceneGpuData()
	{
	}

	void SceneGpuData::init(CRenderer* renderer)
	{
		m_renderer = renderer;
		m_accelerationStructures.init(renderer);
		m_materials.init(renderer);
		m_meshes.init(renderer);
		m_skinning = new SkinningPass(renderer);
	}

	void SceneGpuData::update()
	{
		YAPT_PROFILE_FUNCTION();
		m_materials.update();
		m_meshes.update();
		m_skinning->update(m_meshes);
	}

	void SceneGpuData::shutdown()
	{
		delete m_skinning;
		m_skinning = nullptr;
		m_accelerationStructures.deinit();
		if (m_accelerationStructureCommands != YAPT_NULL_HANDLE)
		{
			Gfx::destroyCommandBufferPool(m_renderer->getGfxHandle(), m_accelerationStructureCommands);
			m_accelerationStructureCommands = YAPT_NULL_HANDLE;
		}
		m_materials.shutdown();
		m_meshes.shutdown();
	}

	BindlessMaterialManager* SceneGpuData::getMaterialManager()
	{
		return &m_materials;
	}

	BindlessMeshManager* SceneGpuData::getMeshManager()
	{
		return &m_meshes;
	}

	bool SceneGpuData::hasSkinningWork() const
	{
		return m_skinning->hasSkinningWork();
	}

	void SceneGpuData::requestAccelerationStructures()
	{
		m_accelerationStructuresRequested = true;
	}

	TopLevelAccelerationStructureHandle SceneGpuData::getTopLevelAccelerationStructure() const
	{
		return m_accelerationStructures.getTopLevelAccelerationStructure();
	}

	CommandBufferHandle SceneGpuData::recordSkinning()
	{
		return m_skinning->record(m_meshes);
	}

	void SceneGpuData::afterSubmit()
	{
		m_skinning->afterSubmit();
	}

	void SceneGpuData::updateAccelerationStructures()
	{
		YAPT_PROFILE_FUNCTION();
		const bool traced = m_accelerationStructuresRequested;
		m_accelerationStructuresRequested = false;
		m_accelerationStructuresUsed |= traced;
		m_accelerationStructures.logStats();
		if (!m_accelerationStructuresUsed || !m_accelerationStructures.needsUpdate(traced)) return;

		m_accelerationStructures.updateBottomLevelStructures(traced);
		if (traced)
		{
			m_accelerationStructures.updateTopLevelStructure();
		}
	}

	CommandBufferHandle SceneGpuData::recordAccelerationStructureUpdates()
	{
		if (!m_accelerationStructures.hasBuilds()) return YAPT_NULL_HANDLE;

		GfxApiHandle gfx = m_renderer->getGfxHandle();
		if (m_accelerationStructureCommands == YAPT_NULL_HANDLE)
		{
			m_accelerationStructureCommands = Gfx::createCommandBufferPool(gfx, 1, Gfx::getQueueId(gfx, QueueType::QUEUE_TYPE_GRAPHICS), "Scene acceleration structures");
		}
		Gfx::resetCommandPool(gfx, m_accelerationStructureCommands);
		CommandBufferHandle commands = Gfx::startRecording(gfx, m_accelerationStructureCommands, 0);
		GpuTimerId timer = Gfx::beginGpuTimer(gfx, commands, "Acceleration structures");

		m_accelerationStructures.recordBuilds(commands);

		if (timer != INVALID_GPU_TIMER)
		{
			Gfx::endGpuTimer(gfx, commands, timer);
		}
		Gfx::stopRecording(gfx, commands);
		return commands;
	}
}
