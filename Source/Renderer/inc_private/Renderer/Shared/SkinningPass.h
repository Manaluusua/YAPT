#pragma once

#include <Renderer/Shared/PoseSlotInternal.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Common/Vector.h>

namespace YAPT
{
	class BindlessMeshManager;
	class CRenderer;

	struct SkinningJobGPU;
	struct SkinningChunkGPU;
	struct SkinnedEntryGPU;
	struct SkinnedMeshletGPU;

	/**
		Skins the pose slots that the last commit updated and writes the new bounds into their mesh entries and meshlets.

		It has a render graph of its own, whose last nodes leave the skinned vertices, mesh entries and meshlets readable for every shader and for
		acceleration structure builds. The pipelines read them without binding them in a slot, and have to: the graph notes its buffers as common
		again on DX12 when it ends, so a graph after it that did bind one would create a wrong barrier.

		The results are overwritten in place. That is safe because this pass always uploads, and a frame that uploads starts on the GPU after the
		previous one has finished.
	*/
	class SkinningPass
	{
	public:
		explicit SkinningPass(CRenderer* renderer);
		~SkinningPass();
		YAPT_NOCOPY(SkinningPass);

		//all of these on the render thread. Once per frame after the mesh entries were updated
		void update(const BindlessMeshManager& meshes);
		//since the last update, false when it only wrote bounds
		bool hasSkinningWork() const;
		//after the frame's executeBegin, null when there is nothing to do
		CommandBufferHandle record(const BindlessMeshManager& meshes);
		void afterSubmit();

	private:
		//where a slot's part of each list starts
		struct SlotLists
		{
			PoseSlotId slot;
			bool isSkinned; //otherwise only the bounds of its meshlets are written again
			uint32_t firstJob;
			uint32_t firstChunk;
			uint32_t firstEntry;
			uint32_t firstMeshlet;
			uint32_t firstJointMatrix;
		};

		struct ListCounts
		{
			uint32_t jobs;
			uint32_t chunks;
			uint32_t entries;
			uint32_t meshlets;
			uint32_t jointMatrices;
		};

		struct MappedLists
		{
			SkinningJobGPU* jobs;
			SkinningChunkGPU* chunks;
			SkinnedEntryGPU* entries;
			SkinnedMeshletGPU* meshlets;
			mat3x4p* jointMatrices;
		};

		struct PageChunks
		{
			uint32_t page;
			uint32_t firstChunk;
			uint32_t chunkCount;
		};

		void initialize();
		void gatherSlots(const BindlessMeshManager& meshes);
		void addSlot(const BindlessMeshManager& meshes, PoseSlotId id, bool isSkinned);
		void uploadLists(const BindlessMeshManager& meshes);
		void writeSlot(const BindlessMeshManager& meshes, const SlotLists& lists, const MappedLists& mapped) const;
		void updateDescriptors(const BindlessMeshManager& meshes);
		void logStats();

		void executeSkinVertices(CommandBufferHandle commandBuffer);
		void executeUpdateEntries(CommandBufferHandle commandBuffer);
		void executeUpdateMeshlets(CommandBufferHandle commandBuffer);

		CRenderer* m_renderer;
		GfxApiHandle m_gfx;
		OptionsVarHandle m_logStatsVar;

		//created when there is something to skin for the first time
		RenderGraph* m_graph;
		RenderGraphResourceId m_pagesResource;
		RenderGraphResourceId m_entriesResource;
		RenderGraphResourceId m_meshletsResource;
		PostProcessComputePassUtility m_skinVertices;
		PostProcessComputePassUtility m_updateEntries;
		PostProcessComputePassUtility m_updateMeshlets;

		DynamicSizeGpuBufferHelper<SkinningJobGPU> m_jobs;
		DynamicSizeGpuBufferHelper<SkinningChunkGPU> m_chunks;
		DynamicSizeGpuBufferHelper<SkinnedEntryGPU> m_skinnedEntries;
		DynamicSizeGpuBufferHelper<SkinnedMeshletGPU> m_skinnedMeshlets;
		DynamicSizeGpuBufferHelper<mat3x4p> m_jointMatrices;

		//this frame's work
		Vector<SlotLists> m_slots;
		Vector<PageChunks> m_pageChunks;
		ListCounts m_counts;
		uint32_t m_skinnedFrame;
		bool m_isRecorded;

		uint64_t m_skinnedVertexCount; //in this frame
		uint64_t m_boundsResetCount;
		uint64_t m_lastStatsFrame;
	};
}
