#pragma once

#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/Utility/AccelerationStructureHelper.h>
#include <Common/Vector.h>

namespace YAPT
{
	class CRenderer;
	class SkinningPass;

	//GPU copies of the scene shared by every pipeline, updated once per frame on the render thread before any pipeline prepares.
	//a mesh keeps its entry index for its whole life, material entries may move when the material version changes.
	//both buffers may be reallocated when their version changes, so take their views again
	class SceneGpuData
	{
	public:
		SceneGpuData();
		~SceneGpuData();

		void init(CRenderer* renderer);
		void update();
		void shutdown();

		RENDERER_MODULE_INTERFACE BindlessMaterialManager* getMaterialManager();
		RENDERER_MODULE_INTERFACE BindlessMeshManager* getMeshManager();

		//from a pipeline's prepare, in every frame that traces: only then they follow the scene. Nothing pays for them before the first request,
		//later frames without one still keep the structures of the meshes up to date.
		//every instance uses its SceneInstanceData index as instance id and hit group offset, so pipelines lay their shader tables out the same way
		RENDERER_MODULE_INTERFACE void requestAccelerationStructures();
		//valid from the execute phase of the frame that requested them, may change whenever the scene does
		RENDERER_MODULE_INTERFACE TopLevelAccelerationStructureHandle getTopLevelAccelerationStructure() const;

		//render thread, after the frame's executeBegin: skins the pose slots that changed, null when none did. Submitted ahead of everything that reads meshes
		CommandBufferHandle recordSkinning();
		//render thread, after every pipeline prepared and before the frame's executeBegin
		void updateAccelerationStructures();
		//render thread, after the frame's executeBegin: records the builds that the update found, null without any
		CommandBufferHandle recordAccelerationStructureUpdates();
		//render thread, after the command buffers above were submitted
		void afterSubmit();

	private:
		void updateTopLevelStructure();

		CRenderer* m_renderer;
		BindlessMaterialManager m_materials;
		BindlessMeshManager m_meshes;
		SkinningPass* m_skinning;

		AccelerationStructureHelper m_accelerationStructures;
		CommandBufferPoolHandle m_accelerationStructureCommands;
		Vector<size_t> m_instanceOffsets;
		bool m_accelerationStructuresRequested; //this frame
		bool m_accelerationStructuresUsed; //by any frame so far
	};
}
