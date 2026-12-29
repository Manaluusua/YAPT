#pragma once

#include <Math/Math.h>
#include <RealtimeRenderer/RealtimeFrameHistory.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/GfxTypes.h>
#include <Renderer/Shared/SceneInstanceData.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Renderer/Shared/RenderObjectManager.h>
#include <Math/AABB.h>
#include <Common/Vector.h>
#include <unordered_map>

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
		vec4p nearFar; //xy: near and far plane distance, zw: pixels per world unit along x and y at view distance 1
		vec4p cameraPositionWS;
		mat4p worldToView;
		mat4p prevWorldToClip;
		mat4p clipToPrevClip; //exactly the identity while the camera stands still
		vec4p prevCameraPositionWS;
		vec4p prevViewRays[3]; //world space, at view distance 1: through the corner of pixel (0, 0), change per pixel in x and in y
		vec4p prevNearFar; //like nearFar
		uvec4p history; //x: REALTIME_HISTORY_VALID, y: frame index, truncated like MeshEntryGPU::skinnedFrame
	};

	//keep in sync with realtime/shadowInvalidate.comp: a world space box whose shadow pages are rendered again
	struct ShadowInvalidationGPU
	{
		vec4p boundsMin;
		vec4p boundsMax;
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
		const RealtimeFrameHistory& getFrameHistory() const { return m_frameHistory; }

		BufferViewHandle getViewConstantsView() { return m_viewConstants.getView(); }
		//this frame's Realtime.DebugView option and _DEBUG.Culling.PyramidMip
		int32_t getDebugView() const { return m_debugView; }
		int32_t getDebugPyramidMip() const { return m_debugPyramidMip; }

		uint32_t getInstanceCount() const { return (uint32_t)m_instanceData.getInstanceCount(); }
		//over all instances: meshlets, and chunks of up to CULL_MESHLET_CHUNK_SIZE meshlets per instance
		uint32_t getMeshletCount() const { return m_meshletCount; }
		uint32_t getMeshletChunkCount() const { return m_meshletChunkCount; }

		//this frame's boxes whose shadow pages have to be rendered again: where shadow casting render objects were created, destroyed,
		//changed or got a new pose since the last update (old and new bounds), and every frame the casters flagged
		//RENDEROBJECT_FLAG_SHADOW_ALWAYS_INVALIDATE. The view has at least one entry
		BufferViewHandle getShadowInvalidationsView() const { return m_shadowInvalidationBuffer.getBufferViewHandle(); }
		uint32_t getShadowInvalidationCount() const { return (uint32_t)m_shadowInvalidations.size(); }

	private:

		//what a render object's shadow depends on, as of the last update
		struct ShadowCasterState
		{
			mat4 objToWorld;
			MeshIndex mesh;
			uint32_t poseSlot;
			uint64_t poseVersion;
			AABB bounds;
			bool castShadow;
			bool alwaysInvalidate;
			uint64_t lastSeenComparison;

			bool isPosed() const { return castShadow && poseSlot != RenderObjectPose::NO_SLOT; }
		};

		struct PosedShadowCaster
		{
			RenderObjectId id;
			ShadowCasterState* state;
		};

		void updateViewConstants(uvec2 renderResolution);
		void countMeshlets();
		void updateShadowCasters();
		void compareAllShadowCasters();
		void compareShadowCaster(size_t dataIndex);
		void comparePosedShadowCasters();
		void forgetShadowCaster(const ShadowCasterState& state);
		void gatherShadowCasterLists();
		void addShadowInvalidation(const AABB& bounds);
		void uploadShadowInvalidations();

		CRenderer* m_renderer;
		BindlessMaterialManager* m_matMngr;
		BindlessMeshManager* m_meshMngr;

		RealtimeFrameHistory m_frameHistory;
		SceneInstanceData m_instanceData;
		FixedSizeGpuBufferHelper<RealtimeViewConstants> m_viewConstants;

		uint32_t m_meshletCount;
		uint32_t m_meshletChunkCount;
		int32_t m_debugView;
		int32_t m_debugPyramidMip;
		OptionsVarHandle m_debugViewVar;
		IntVarHandle m_pyramidMipVar;
		OptionsVarHandle m_logMotionStatsVar;
		bool m_firstUpdate;
		uint64_t m_lastMeshVersion = 0;
		uint64_t m_lastLayoutVersion = 0;
		uint64_t m_lastRenderObjectVersion = 0;
		uint64_t m_lastPoseVersion = 0;

		std::unordered_map<RenderObjectId, ShadowCasterState> m_shadowCasters;
		uint64_t m_comparisonCount = 0; //of all casters
		Vector<PosedShadowCaster> m_posedShadowCasters;
		Vector<RenderObjectId> m_alwaysInvalidateCasters;
		bool m_shadowCasterListsOutdated = false; //the two above
		Vector<ShadowInvalidationGPU> m_shadowInvalidations;
		DynamicSizeGpuBufferHelper<ShadowInvalidationGPU> m_shadowInvalidationBuffer;
	};
}
