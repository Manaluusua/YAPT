#pragma once

#include <Gfx/GfxApi.h>
#include <Renderer/CommonDefines.h>
#include <Common/Vector.h>
#include <Common/CommonUtilities.h>
#include <string.h>
#include <Renderer/Shared/RenderObjectManager.h>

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

		//traced: something traces this frame. Other frames only maintain the structures of the meshes and release those of pose slots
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
			uint64_t poseVersion = 0; //of the pose they were built from, only for pose slots
		};

		struct TemporaryContainers
		{
			Vector<AccelerationStructureGeometryDefinition> geomDefs;
			Vector<AccelerationStructureInstanceDefinition> instanceDefs;
			Vector<BLASArray*> newBlasArrays;
			Vector<BottomLevelAccelerationStructureDefinition> blasDefs;
			Vector<BottomLevelAccelerationStructureHandle> blasHandlesToRelease;

			void clear()
			{
				geomDefs.clear();
				instanceDefs.clear();
				newBlasArrays.clear();
				blasDefs.clear();
				blasHandlesToRelease.clear();
			}
		};

		void updateMeshStructures();
		void releaseOutdatedPoseSlotStructures();
		void updatePoseSlotStructures();
		void addNewStructures(const MeshInternal& mesh, const PoseSlotInternal* slot, size_t meshIndexInSlot);

		TemporaryContainers m_temporaryContainers;
		Vector<BLASArray> m_blasArrayPerMesh;
		Vector<BLASArray> m_blasArrayPerPoseSlot; //of the slot's meshes in order

		CRenderer* m_renderer;
		TopLevelAccelerationStructureHandle m_tlasHandle;
		size_t m_instanceCapacity;
		size_t m_instanceCount;

		uint64_t m_lastMeshVersion;
		uint64_t m_lastPoseSlotVersion;
		uint64_t m_lastPoseVersion;
		uint64_t m_lastRenderObjectVersion;
		uint64_t m_lastAlphaMaskVersion;

		bool m_blasSetChanged; //since the instances were written
		bool m_blasBuilt; //since the top level was built
		bool m_isFirstUpdate;

		//of this frame
		Vector<BottomLevelAccelerationStructureHandle> m_blasesToBuild;
		bool m_buildTopLevel;

	};
}
