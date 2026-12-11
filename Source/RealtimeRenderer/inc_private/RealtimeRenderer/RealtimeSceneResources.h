#pragma once

#include <Math/Math.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/GfxTypes.h>
#include <Renderer/Shared/SceneInstanceData.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <vector>

namespace YAPT
{
	class CRenderer;
	class RenderResourcesPool;
	class BindlessMaterialManager;
	class BindlessMeshManager;

	//keep in sync with realtimeCommon.hlsl
	struct RealtimeViewConstants
	{
		mat4p worldToClip;
		mat4p clipToWorld;
		vec4p renderResolution; //xy: resolution, zw: 1/resolution
		vec4p nearFar; //xy: near and far plane distance
		vec4p cameraPositionWS;
	};

	class RealtimeSceneResources
	{
	public:

		RealtimeSceneResources();
		~RealtimeSceneResources();

		void init(CRenderer* rend, RenderResourcesPool* pipelineLifetimeResources, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr);
		void shutdown();
		void update(uvec2 renderResolution);

		BindlessMaterialManager* getMaterialManager() const { return m_matMngr; }
		BindlessMeshManager* getMeshManager() const { return m_meshMngr; }
		const SceneInstanceData& getInstanceData() const { return m_instanceData; }

		BufferViewHandle getViewConstantsView() { return m_viewConstants.getView(); }
		//this frame's Realtime.DebugView option and _DEBUG.Culling.PyramidMip
		int32_t getDebugView() const { return m_debugView; }
		int32_t getDebugPyramidMip() const { return m_debugPyramidMip; }

		uint32_t getInstanceCount() const { return m_instanceCount; }
		//over all instances: meshlets, and chunks of up to CULL_MESHLET_CHUNK_SIZE meshlets per instance
		uint32_t getMeshletCount() const { return m_meshletCount; }
		uint32_t getMeshletChunkCount() const { return m_meshletChunkCount; }

	private:

		bool hasSceneChanged();
		void rebuildInstances();

		CRenderer* m_renderer;
		BindlessMaterialManager* m_matMngr;
		BindlessMeshManager* m_meshMngr;

		SceneInstanceData m_instanceData;
		FixedSizeGpuBufferHelper<RealtimeViewConstants> m_viewConstants;

		std::vector<size_t> m_instanceOffsetPerRenderObject;
		uint32_t m_instanceCount;
		uint32_t m_meshletCount;
		uint32_t m_meshletChunkCount;
		int32_t m_debugView;
		int32_t m_debugPyramidMip;
		OptionsVarHandle m_debugViewVar;
		IntVarHandle m_pyramidMipVar;
		bool m_firstUpdate;
		uint64_t m_lastMeshVersion = 0;
		uint64_t m_lastMaterialVersion = 0;
		uint64_t m_lastRenderObjectVersion = 0;
	};
}
