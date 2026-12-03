#ifndef YAPT_SHARED_MESHLETCULLENTRIESSTAGE_H
#define YAPT_SHARED_MESHLETCULLENTRIESSTAGE_H

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/GrowableGraphBuffer.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Math/Math.h>
#include <cullingTypes.h>

namespace YAPT
{
	class SceneInstanceData;
	class BindlessMeshManager;

	//expands a CullingStage's visible instance list into one CullEntryGPU per front facing meshlet (world AABB,
	//payload = slot), for a second CullingStage with CullingStageDesc::gpuEntryCount. The records output holds the
	//(instance index, meshlet buffer index) of each slot, CULL_MESHLET_RECORD_SIZE_IN_BYTES each.
	//The entry buffers start at Culling.MeshletEntryBudget entries (at most the scene's meshlet count). A frame that
	//needs more drops the extra entries, the needed count is read back and the buffers grow a few frames later.
	class MeshletCullEntriesStage final : public RenderStage
	{
	public:

		enum MeshletCullEntriesStageConnection
		{
			MESHLETCULLENTRIES_STAGE_CONNECTION_VISIBLE_INSTANCES, //input, CullingStage visible list of instance indices
			MESHLETCULLENTRIES_STAGE_CONNECTION_VISIBLE_INSTANCES_ARGS, //input, its dispatch args
			MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRIES,
			MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRY_COUNT,
			MESHLETCULLENTRIES_STAGE_CONNECTION_ENTRY_ARGS,
			MESHLETCULLENTRIES_STAGE_CONNECTION_RECORDS
		};

		MeshletCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr);
		~MeshletCullEntriesStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};
		virtual void afterSubmit() override;

		RENDERER_MODULE_INTERFACE virtual RenderStageConnection getOutputConnection(size_t id) override;
		RENDERER_MODULE_INTERFACE virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		//call before the pipeline's update every frame. meshletCount: total meshlets of all instances,
		//chunkCount: sum of ceil(meshletCount / CULL_MESHLET_CHUNK_SIZE) per instance
		RENDERER_MODULE_INTERFACE void setCapacities(uint32_t meshletCount, uint32_t chunkCount);
		//entries this frame can hold, valid after setCapacities. The CullingStage culling the entries needs it as its entry count
		RENDERER_MODULE_INTERFACE uint32_t getEntryCapacity() const;
		//for the cone test, ignored while _DEBUG.Culling.Freeze is on
		RENDERER_MODULE_INTERFACE void setCameraPosition(const vec3& positionWS);
		RENDERER_MODULE_INTERFACE void setConeCullingEnabled(bool enabled);

	private:

		struct Constants
		{
			vec4p cameraPositionWS;
			uint32_t mask;
			uint32_t entryCapacity;
			uint32_t chunkCapacity;
			uint32_t flags;
		};

		void executeReset(const RenderGraphNodeExecutionContext& execContext);
		void executeChunks(const RenderGraphNodeExecutionContext& execContext);
		void executeEntries(const RenderGraphNodeExecutionContext& execContext);
		void readBackNeededEntries();

		const SceneInstanceData* m_instanceData;
		BindlessMeshManager* m_meshMngr;

		ComputeNode* m_resetNode;
		ComputeNode* m_chunkNode;
		ComputeNode* m_entryNode;
		PostProcessComputePassUtility m_resetPass;
		PostProcessComputePassUtility m_chunkPass;
		PostProcessComputePassUtility m_entryPass;
		FixedSizeGpuBufferHelper<Constants> m_constants;

		GrowableGraphBuffer m_chunks;
		GrowableGraphBuffer m_entries;
		GrowableGraphBuffer m_records;
		BufferHandle m_chunkArgs;
		BufferHandle m_entryCount;
		BufferHandle m_entryArgs;

		uint32_t m_entryCapacity;
		uint32_t m_grownEntryCapacity;
		uint32_t m_chunkCapacity;
		vec4p m_cameraPosition;
		bool m_coneCullingEnabled;
		OptionsVarHandle m_freezeVar;
		IntVarHandle m_budgetVar;

		BufferHandle m_neededReadback;
		FenceHandle m_neededFence;
	};

	RENDERER_MODULE_INTERFACE MeshletCullEntriesStage* createMeshletCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr);
}
#endif
