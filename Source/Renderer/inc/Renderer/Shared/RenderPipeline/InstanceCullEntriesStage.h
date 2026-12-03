#ifndef YAPT_SHARED_INSTANCECULLENTRIESSTAGE_H
#define YAPT_SHARED_INSTANCECULLENTRIESSTAGE_H

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <cullingTypes.h>

namespace YAPT
{
	class SceneInstanceData;
	class BindlessMeshManager;

	//writes one CullEntryGPU per instance (render object * submesh) of a pipeline's SceneInstanceData: the submesh's
	//bounds in world space, payload = instance index
	class InstanceCullEntriesStage final : public RenderStage
	{
	public:

		enum InstanceCullEntriesStageConnection
		{
			INSTANCECULLENTRIES_STAGE_CONNECTION_ENTRIES
		};

		InstanceCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr);
		~InstanceCullEntriesStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		RENDERER_MODULE_INTERFACE virtual RenderStageConnection getOutputConnection(size_t id) override;
		RENDERER_MODULE_INTERFACE virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		//call before the pipeline's update every frame
		RENDERER_MODULE_INTERFACE void setInstanceCount(uint32_t instanceCount);

	private:

		struct Constants
		{
			uint32_t instanceCount;
			uint32_t mask;
			uint32_t pad[2];
		};

		void execute(const RenderGraphNodeExecutionContext& execContext);
		void ensureCapacity(uint32_t instanceCount);

		const SceneInstanceData* m_instanceData;
		BindlessMeshManager* m_meshMngr;

		ComputeNode* m_node;
		PostProcessComputePassUtility m_pass;
		FixedSizeGpuBufferHelper<Constants> m_constants;

		BufferHandle m_entries;
		uint32_t m_capacity;
		uint32_t m_instanceCount;
	};

	RENDERER_MODULE_INTERFACE InstanceCullEntriesStage* createInstanceCullEntriesStage(const SceneInstanceData* instanceData, BindlessMeshManager* meshMngr);
}
#endif
