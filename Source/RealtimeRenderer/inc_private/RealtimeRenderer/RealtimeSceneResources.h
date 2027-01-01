#pragma once

#include <Math/Math.h>
#include <RealtimeRenderer/RealtimeFrameHistory.h>
#include <RealtimeRenderer/RealtimeInstanceMotion.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/GfxTypes.h>
#include <Renderer/Shared/SceneInstanceData.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Renderer/Shared/RenderObjectManager.h>
#include <Math/AABB.h>
#include <Common/Vector.h>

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
		vec4p viewRays[3]; //world space, at view distance 1: through the corner of pixel (0, 0), change per pixel in x and in y
		mat4p prevWorldToClip;
		mat4p clipToPrevClip; //exactly the identity while the camera stands still
		vec4p prevCameraPositionWS;
		vec4p prevViewRays[3]; //like viewRays
		vec4p prevNearFar; //like nearFar
		uvec4p history; //x: REALTIME_HISTORY_*, y: frame index, truncated like MeshEntryGPU::skinnedFrame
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
		//keepsPixelSurfaces: see RealtimeFrameHistory::beginFrame
		void update(uvec2 renderResolution, bool keepsPixelSurfaces);

		BindlessMaterialManager* getMaterialManager() const { return m_matMngr; }
		BindlessMeshManager* getMeshManager() const { return m_meshMngr; }
		const SceneInstanceData& getInstanceData() const { return m_instanceData; }
		const RealtimeFrameHistory& getFrameHistory() const { return m_frameHistory; }
		const RealtimeInstanceMotion& getInstanceMotion() const { return m_instanceMotion; }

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

		//of the objects that were created or destroyed since the last update, or got another mesh (old and new bounds)
		const Vector<AABB>& getReplacedObjectBounds() const { return m_replacedObjectBounds; }

	private:

		//what a render object's shadow and motion depend on, as of the last update
		struct RenderedObjectState
		{
			mat4 objToWorld;
			MeshIndex mesh;
			uint32_t firstMeshEntry;
			uint32_t poseSlot;
			uint64_t poseVersion;
			AABB bounds;
			bool castShadow = false;
			bool alwaysInvalidate = false;
			bool exists = false;
			uint64_t lastSeenComparison = 0;

			bool isPosedShadowCaster() const { return castShadow && poseSlot != RenderObjectPose::NO_SLOT; }
		};

		void updateViewConstants(uvec2 renderResolution);
		void countMeshlets();
		void updateObjectStates();
		void compareAllObjects();
		void compareObject(size_t dataIndex);
		void comparePosedShadowCasters();
		void forgetObject(RenderedObjectState& state);
		void gatherShadowCasterLists();
		void addShadowInvalidation(const AABB& bounds);
		void uploadShadowInvalidations();
		void logMotionStatistics() const;

		CRenderer* m_renderer;
		BindlessMaterialManager* m_matMngr;
		BindlessMeshManager* m_meshMngr;

		RealtimeFrameHistory m_frameHistory;
		RealtimeInstanceMotion m_instanceMotion;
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

		Vector<RenderedObjectState> m_objectStates; //by render object id
		uint64_t m_comparisonCount = 0; //of all objects
		Vector<RenderObjectId> m_posedShadowCasters;
		Vector<RenderObjectId> m_alwaysInvalidateCasters;
		bool m_shadowCasterListsOutdated = false; //the two above
		Vector<AABB> m_replacedObjectBounds;
		Vector<ShadowInvalidationGPU> m_shadowInvalidations;
		DynamicSizeGpuBufferHelper<ShadowInvalidationGPU> m_shadowInvalidationBuffer;
	};
}
