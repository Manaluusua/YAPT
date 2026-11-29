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

		RENDERER_MODULE_INTERFACE void updateBottomLevelStructures(CommandBufferHandle commandBuffer);

		RENDERER_MODULE_INTERFACE void updateTopLevelStructures(CommandBufferHandle commandBuffer, PerInstanceParamsCallback paramsCallback, void* userData);

		//paramsHandler(arrayIndex, id, submeshIndex, instanceIdOut, instanceMaskOut, hitGroupShaderTableOffset, forceNonOpaqueOut)
		template<typename PerInstanceParamsHandler>
		void updateTopLevelStructures(CommandBufferHandle commandBuffer, PerInstanceParamsHandler& paramsHandler)
		{
			updateTopLevelStructures(commandBuffer,
				[](void* userData, size_t arrayIndex, RenderObjectId id, size_t submeshIndex, uint32_t& instanceIdOut, uint32_t& instanceMaskOut, size_t& hitGroupShaderTableOffset, bool& forceNonOpaqueOut)
				{
					(*static_cast<PerInstanceParamsHandler*>(userData))(arrayIndex, id, submeshIndex, instanceIdOut, instanceMaskOut, hitGroupShaderTableOffset, forceNonOpaqueOut);
				}, &paramsHandler);
		}

		TopLevelAccelerationStructureHandle getTopLevelAccelerationStructure() const { return m_tlasHandle; }
	private:

		RENDERER_MODULE_INTERFACE bool doesTopLevelAccelerationStructureNeedRebuild();
		RENDERER_MODULE_INTERFACE void fillInstanceTransform(const mat4& src, float dst[12]);

		struct MeshBLASArray
		{
			void pushToArrayAndClear(Vector<BottomLevelAccelerationStructureHandle>& arr)
			{
				for (size_t k = 0; k < blasPerSubMesh.size(); ++k)
				{
					if (blasPerSubMesh[k] != YAPT_NULL_HANDLE)
					{
						arr.push_back(blasPerSubMesh[k]);
						blasPerSubMesh[k] = YAPT_NULL_HANDLE;
					}
				}
			}

			void resize(size_t size)
			{
				blasPerSubMesh.resize(size);
			}

			size_t fill(BottomLevelAccelerationStructureHandle* dataInput)
			{
				memcpy(blasPerSubMesh.data(), dataInput, sizeof(BottomLevelAccelerationStructureHandle) * blasPerSubMesh.size());
				return blasPerSubMesh.size();
			}

			Vector<BottomLevelAccelerationStructureHandle> blasPerSubMesh;
		};

		struct TemporaryContainers
		{
			Vector<AccelerationStructureGeometryDefinition> geomDefs;
			Vector<AccelerationStructureInstanceDefinition> instanceDefs;
			Vector<size_t> meshIndexOfBlas;
			Vector<BottomLevelAccelerationStructureDefinition> blasDefs;
			Vector<BottomLevelAccelerationStructureHandle> blasHandles;
			Vector<BottomLevelAccelerationStructureHandle> blasHandlesToRelease;

			void clear()
			{
				geomDefs.clear();
				instanceDefs.clear();
				meshIndexOfBlas.clear();
				blasDefs.clear();
				blasHandles.clear();
				blasHandlesToRelease.clear();
			}
		};

		TemporaryContainers m_temporaryContainers;
		Vector<MeshBLASArray> m_blasArrayPerMesh;

		CRenderer* m_renderer;
		TopLevelAccelerationStructureHandle m_tlasHandle;

		uint64_t m_lastMeshVersion;
		uint64_t m_lastRenderObjectVersion;
		uint64_t m_lastAlphaMaskVersion;

		bool m_blasHadChanges;
		bool m_isFirstUpdate;

	};
}
