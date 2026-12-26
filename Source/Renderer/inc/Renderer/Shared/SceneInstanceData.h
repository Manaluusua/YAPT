#pragma once

#include <Math/Math.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Renderer/Shared/RenderObjectManager.h>
#include <Common/Vector.h>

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

		struct SceneData
		{
			const RenderObjectId* ids;
			const MaterialPerSubmeshArray* materials;
			const MeshIndex* meshes;
			const RenderObjectPose* poses;
			const size_t* instanceOffsetPerRenderObject;
			const mat4* objToWorldMatrices;
			const mat4* worldToObjMatrices;
			const uint32_t* flags;
			size_t objectCount;
			size_t instancesCount;
		};

		RENDERER_MODULE_INTERFACE SceneInstanceData();
		RENDERER_MODULE_INTERFACE ~SceneInstanceData();

		RENDERER_MODULE_INTERFACE void init(CRenderer* rend, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr);
		RENDERER_MODULE_INTERFACE void shutdown();
		RENDERER_MODULE_INTERFACE void update(const SceneData& sceneData);

		BufferViewHandle getTransformsBufferView() const { return m_transformData.getBufferViewHandle(); }
		BufferViewHandle getMaterialAndMeshIndicesBufferView() const { return m_materialAndMeshIndices.getBufferViewHandle(); }
		//one uint per instance, RENDEROBJECT_FLAG_*
		BufferViewHandle getFlagsBufferView() const { return m_flags.getBufferViewHandle(); }
		RENDERER_MODULE_INTERFACE size_t getInstanceOffset(size_t renderObjectDataIndex) const;

		//offsetsOut needs room for one entry per render object (RenderObjectManager::getNumberOfObjects)
		RENDERER_MODULE_INTERFACE static size_t computeInstanceOffsets(CRenderer* rend, size_t* offsetsOut);
		RENDERER_MODULE_INTERFACE static SceneData gatherSceneData(CRenderer* rend, const size_t* instanceOffsets, size_t instanceCount);

	private:
		CRenderer* m_renderer;
		BindlessMaterialManager* m_materialMngr;
		BindlessMeshManager* m_meshMngr;
		DynamicSizeGpuBufferHelper<uvec2p> m_materialAndMeshIndices;
		DynamicSizeGpuBufferHelper<RenderObjectTransformDataGPU> m_transformData;
		DynamicSizeGpuBufferHelper<uint32_t> m_flags;
		Vector<size_t> m_instanceOffsetPerRenderObject;
	};
}
