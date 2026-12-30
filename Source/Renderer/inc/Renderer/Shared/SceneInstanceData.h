#pragma once

#include <Math/Math.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/InstanceChangeTracker.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>

namespace YAPT
{
	class CRenderer;
	class BindlessMaterialManager;
	class BindlessMeshManager;

	struct RenderObjectTransformDataGPU
	{
		vec4p objToWorldR0;
		vec4p objToWorldR1;
		vec4p objToWorldR2;
		vec4p worldToObjectR0;
		vec4p worldToObjectR1;
		vec4p worldToObjectR2;
	};

	//per instance (render object * submesh) transforms, material/mesh entry indices and render object flags, keep in sync with
	//sceneInstanceData.hlsl and sceneInstanceFlags.hlsl
	class SceneInstanceData
	{
	public:
		RENDERER_MODULE_INTERFACE SceneInstanceData();
		RENDERER_MODULE_INTERFACE ~SceneInstanceData();

		RENDERER_MODULE_INTERFACE void init(CRenderer* rend, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr);
		RENDERER_MODULE_INTERFACE void shutdown();
		//writes the instances that changed since the last update, no matter how many frames were skipped. The buffers may be replaced
		RENDERER_MODULE_INTERFACE void update();

		BufferViewHandle getTransformsBufferView() const { return m_transformData.getBufferViewHandle(); }
		BufferViewHandle getMaterialAndMeshIndicesBufferView() const { return m_materialAndMeshIndices.getBufferViewHandle(); }
		//one uint per instance, RENDEROBJECT_FLAG_*
		BufferViewHandle getFlagsBufferView() const { return m_flags.getBufferViewHandle(); }
		size_t getInstanceCount() const { return m_changes.getInstanceCount(); }
		size_t getInstanceOffset(size_t renderObjectDataIndex) const { return m_changes.getInstanceOffset(renderObjectDataIndex); }
		const InstanceChangeTracker& getChangeTracker() const { return m_changes; }

	private:
		void writeInstances(const InstanceChangeTracker::Range& objects);

		CRenderer* m_renderer;
		BindlessMaterialManager* m_materialMngr;
		BindlessMeshManager* m_meshMngr;
		DynamicSizeGpuBufferHelper<uvec2p> m_materialAndMeshIndices;
		DynamicSizeGpuBufferHelper<RenderObjectTransformDataGPU> m_transformData;
		DynamicSizeGpuBufferHelper<uint32_t> m_flags;
		InstanceChangeTracker m_changes;
		uint64_t m_lastMaterialVersion;
	};
}
