#ifndef YAPT_SHARED_CULLINGSTAGE_H
#define YAPT_SHARED_CULLINGSTAGE_H

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Math/Math.h>
#include <cullingTypes.h>

namespace YAPT
{
	//keep in sync with culling/cullingCommon.hlsl
	struct CullViewGPU
	{
		vec4p planes[6];
		mat4p worldToClip;
		mat4p prevWorldToClip;
		uint32_t includeMask;
		uint32_t flags;
		uint32_t pad[2];
	};

	struct CullingStageDesc
	{
		const char* name;
		//visible entries whose mask shares a bit with this grow the bounds output, 0 leaves the bounds empty
		uint32_t boundsMask;
	};

	//culls generic entries (CullEntryGPU: world AABB, opaque payload, mask) on the GPU, the caller turns the visible
	//payloads into whatever work it needs. One stage per entry source.
	//visible list layout: uint count, 3 uints padding, uint payload[count]. The args output dispatches
	//CULL_THREADGROUP_SIZE threads per group over the list.
	class CullingStage final : public RenderStage
	{
	public:

		enum CullingStageConnection
		{
			CULLING_STAGE_CONNECTION_ENTRIES, //input, CULL_ENTRY_SIZE_IN_BYTES strided storage buffer
			CULLING_STAGE_CONNECTION_VISIBLE_PHASE1,
			CULLING_STAGE_CONNECTION_VISIBLE_PHASE1_ARGS,
			CULLING_STAGE_CONNECTION_BOUNDS
		};

		CullingStage(const CullingStageDesc& desc);
		~CullingStage();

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

		//call before the pipeline's update every frame
		RENDERER_MODULE_INTERFACE void setEntryCount(uint32_t entryCount);
		//viewProjEngine gives the frustum planes, viewProjPlatform projects to the depth buffer
		RENDERER_MODULE_INTERFACE void setMainView(const mat4& viewProjEngine, const mat4& viewProjPlatform, uint32_t includeMask);
		RENDERER_MODULE_INTERFACE void setFrustumCullingEnabled(bool enabled);

	private:

		struct CullConstants
		{
			CullViewGPU view;
			uint32_t entryCount;
			uint32_t boundsMask;
			uint32_t pad[2];
		};

		void executeReset(const RenderGraphNodeExecutionContext& execContext);
		void executePhase1(const RenderGraphNodeExecutionContext& execContext);
		void ensureListCapacity(uint32_t entryCount);
		void updateStats();

		char m_name[64];
		uint32_t m_boundsMask;

		ComputeNode* m_resetNode;
		ComputeNode* m_phase1Node;
		PostProcessComputePassUtility m_resetPass;
		PostProcessComputePassUtility m_phase1Pass;
		FixedSizeGpuBufferHelper<CullConstants> m_constants;

		BufferHandle m_visibleList;
		uint32_t m_visibleListCapacity;
		BufferHandle m_visibleArgs;
		BufferHandle m_bounds;

		uint32_t m_entryCount;
		CullViewGPU m_mainView;
		bool m_frustumEnabled;

		OptionsVarHandle m_freezeVar;
		OptionsVarHandle m_logStatsVar;

		BufferHandle m_statsReadback;
		FenceHandle m_statsFence;
		uint64_t m_lastStatsFrame;
	};

	RENDERER_MODULE_INTERFACE CullingStage* createCullingStage(const CullingStageDesc& desc);
}
#endif
