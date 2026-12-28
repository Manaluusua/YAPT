#pragma once

#include <Gfx/GfxApi.h>
#include <Renderer/CommonDefines.h>
#include <Common/Vector.h>
#include <Common/CommonUtilities.h>
#include <string.h>
#include <Renderer/Shared/RenderObjectManager.h>
#include <Renderer/Shared/RendererVariableHandles.h>

namespace YAPT
{
	class CRenderer;
	class PoseSlotInternal;

	class AccelerationStructureHelper
	{
	public:

		typedef void(*PerInstanceParamsCallback)(void* userData, size_t arrayIndex, RenderObjectId id, size_t submeshIndex,
			uint32_t& instanceIdOut, uint32_t& instanceMaskOut, size_t& hitGroupShaderTableOffset, bool& forceNonOpaqueOut);

		RENDERER_MODULE_INTERFACE AccelerationStructureHelper();
		RENDERER_MODULE_INTERFACE ~AccelerationStructureHelper();
		YAPT_NOCOPY(AccelerationStructureHelper);

		RENDERER_MODULE_INTERFACE void init(CRenderer* renderer);
		RENDERER_MODULE_INTERFACE void deinit();

		//traced: something traces this frame. Other frames only release what is outdated, the next traced frame builds what is missing
		RENDERER_MODULE_INTERFACE bool needsUpdate(bool traced) const;
		//before executeBegin, recordBuilds has to follow in the same frame
		RENDERER_MODULE_INTERFACE void updateBottomLevelStructures(bool traced);

		//only in traced frames, after the bottom level
		RENDERER_MODULE_INTERFACE void updateTopLevelStructure(PerInstanceParamsCallback paramsCallback, void* userData);

		//paramsHandler(arrayIndex, id, submeshIndex, instanceIdOut, instanceMaskOut, hitGroupShaderTableOffset, forceNonOpaqueOut)
		template<typename PerInstanceParamsHandler>
		void updateTopLevelStructure(PerInstanceParamsHandler& paramsHandler)
		{
			updateTopLevelStructure(
				[](void* userData, size_t arrayIndex, RenderObjectId id, size_t submeshIndex, uint32_t& instanceIdOut, uint32_t& instanceMaskOut, size_t& hitGroupShaderTableOffset, bool& forceNonOpaqueOut)
				{
					(*static_cast<PerInstanceParamsHandler*>(userData))(arrayIndex, id, submeshIndex, instanceIdOut, instanceMaskOut, hitGroupShaderTableOffset, forceNonOpaqueOut);
				}, &paramsHandler);
		}

		//what the updates of this frame need, after executeBegin
		RENDERER_MODULE_INTERFACE bool hasBuilds() const;
		RENDERER_MODULE_INTERFACE void recordBuilds(CommandBufferHandle commandBuffer);

		TopLevelAccelerationStructureHandle getTopLevelAccelerationStructure() const { return m_tlasHandle; }

		//every frame, writes to the log now and then when RVARNAME_SKINNING_LOG_STATS is on
		RENDERER_MODULE_INTERFACE void logStats();
	private:

		bool areInstancesOutdated() const;
		bool isTopLevelOutdated() const;
		void updateInstances(PerInstanceParamsCallback paramsCallback, void* userData);

		struct BLASArray
		{
			void pushToArrayAndClear(Vector<BottomLevelAccelerationStructureHandle>& arr)
			{
				for (size_t k = 0; k < blasPerSubMesh.size(); ++k)
				{
					if (blasPerSubMesh[k] != YAPT_NULL_HANDLE)
					{
						arr.push_back(blasPerSubMesh[k]);
					}
				}
				blasPerSubMesh.clear();
			}

			void resize(size_t size)
			{
				blasPerSubMesh.resize(size);
			}

			size_t fill(const BottomLevelAccelerationStructureHandle* dataInput)
			{
				memcpy(blasPerSubMesh.data(), dataInput, sizeof(BottomLevelAccelerationStructureHandle) * blasPerSubMesh.size());
				return blasPerSubMesh.size();
			}

			Vector<BottomLevelAccelerationStructureHandle> blasPerSubMesh;

			//only for pose slots
			uint64_t poseVersion = 0; //of the pose they have
			uint64_t poseFrame = 0; //the frame that gave them this pose
			uint64_t buildFrame = 0;
			uint32_t refitCount = 0; //since the last build
			uint32_t triangleCount = 0;
		};

		//of pose slots
		struct PoseSlotStats
		{
			uint64_t refits = 0;
			uint64_t rebuilds = 0;
			size_t maxTrianglesPerFrame = 0; //rebuilt, since the last log line
			size_t waiting = 0; //after the last update
		};

		struct TemporaryContainers
		{
			Vector<AccelerationStructureGeometryDefinition> geomDefs;
			Vector<AccelerationStructureInstanceDefinition> instanceDefs;
			Vector<BLASArray*> newBlasArrays;
			Vector<BottomLevelAccelerationStructureDefinition> blasDefs;
			Vector<BottomLevelAccelerationStructureHandle> newBlases;
			Vector<BottomLevelAccelerationStructureHandle> blasHandlesToRelease;
			Vector<BLASArray*> poseSlotsToRebuild;

			void clear()
			{
				geomDefs.clear();
				instanceDefs.clear();
				newBlasArrays.clear();
				blasDefs.clear();
				newBlases.clear();
				blasHandlesToRelease.clear();
				poseSlotsToRebuild.clear();
			}
		};

		template<typename Manager>
		bool releaseOutdatedStructures(const Manager& mngr, uint64_t& lastVersion, Vector<BLASArray>& arrays);
		void addMissingMeshStructures();
		bool arePoseSlotStructuresOutdated() const;
		void updatePoseSlotStructures();
		void rebuildPoseSlotStructures();
		void updateInPlace(BLASArray& arr, bool refit);
		void waitForRebuild(const BLASArray& arr);
		void addNewStructures(const MeshInternal& mesh, const PoseSlotInternal* slot, size_t meshIndexInSlot);

		TemporaryContainers m_temporaryContainers;
		Vector<BLASArray> m_blasArrayPerMesh;
		Vector<BLASArray> m_blasArrayPerPoseSlot; //of the slot's meshes in order

		CRenderer* m_renderer;
		IntVarHandle m_maxRefitsVar;
		IntVarHandle m_rebuildTriangleBudgetVar;
		OptionsVarHandle m_logStatsVar;
		TopLevelAccelerationStructureHandle m_tlasHandle;
		size_t m_instanceCapacity;
		size_t m_instanceCount;

		uint64_t m_lastMeshVersion;
		uint64_t m_lastPoseSlotVersion;
		uint64_t m_lastPoseVersion;
		uint64_t m_nextRebuildFrame; //of a pose that is held
		uint64_t m_lastRenderObjectVersion;
		uint64_t m_lastAlphaMaskVersion;

		bool m_blasSetChanged; //since the instances were written
		bool m_blasBuilt; //since the top level was built
		bool m_meshStructuresMissing;

		//of this frame
		Vector<BottomLevelAccelerationStructureBuild> m_bottomLevelBuilds;
		bool m_buildTopLevel;

		PoseSlotStats m_stats;
		uint64_t m_lastStatsFrame;

	};
}
