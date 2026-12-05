#ifndef YAPT_SHARED_CULLINGSTAGE_H
#define YAPT_SHARED_CULLINGSTAGE_H

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/GrowableGraphBuffer.h>
#include <Renderer/Shared/Utility/DepthPyramidBuilder.h>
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
		//the entry count is read from the ENTRY_COUNT input (uint at offset 0) and phase 1 is dispatched over the
		//ENTRY_ARGS input (CULL_THREADGROUP_SIZE entries per group), setEntryCount then only gives the capacity
		bool gpuEntryCount;
		//builds a depth pyramid of the view from the DEPTH_FINAL input, kept as the DEPTH_PYRAMID output for the next frame
		bool occlusion;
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
			CULLING_STAGE_CONNECTION_BOUNDS,
			CULLING_STAGE_CONNECTION_ENTRY_COUNT, //input, only with CullingStageDesc::gpuEntryCount
			CULLING_STAGE_CONNECTION_ENTRY_ARGS, //input, only with CullingStageDesc::gpuEntryCount
			CULLING_STAGE_CONNECTION_DEPTH_FINAL, //input, only with CullingStageDesc::occlusion: the view's depth once everything is drawn
			CULLING_STAGE_CONNECTION_DEPTH_PYRAMID //only with CullingStageDesc::occlusion, R32 float with getDepthPyramidMipCount() mips
		};

		CullingStage(const CullingStageDesc& desc);
		~CullingStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual bool needsRecompile() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};
		virtual void afterSubmit() override;

		RENDERER_MODULE_INTERFACE virtual RenderStageConnection getOutputConnection(size_t id) override;
		RENDERER_MODULE_INTERFACE virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

		//call before the pipeline's update every frame, an upper bound with CullingStageDesc::gpuEntryCount
		RENDERER_MODULE_INTERFACE void setEntryCount(uint32_t entryCount);
		//viewProjEngine gives the frustum planes, viewProjPlatform projects to the depth buffer
		RENDERER_MODULE_INTERFACE void setMainView(const mat4& viewProjEngine, const mat4& viewProjPlatform, uint32_t includeMask);
		RENDERER_MODULE_INTERFACE void setFrustumCullingEnabled(bool enabled);
		//for slots reading the DEPTH_PYRAMID output, fixed until the graph recompiles
		RENDERER_MODULE_INTERFACE uint32_t getDepthPyramidMipCount() const;

	private:

		struct CullConstants
		{
			CullViewGPU view;
			uint32_t entryCount;
			uint32_t boundsMask;
			uint32_t listCapacity;
			uint32_t pad;
		};

		void executeReset(const RenderGraphNodeExecutionContext& execContext);
		void executePhase1(const RenderGraphNodeExecutionContext& execContext);
		void executeBuildPyramid(const RenderGraphNodeExecutionContext& execContext);
		void updateStats();
		uvec2 getRenderResolution();

		char m_name[64];
		uint32_t m_boundsMask;
		bool m_gpuEntryCount;
		bool m_occlusion;

		ComputeNode* m_resetNode;
		ComputeNode* m_phase1Node;
		PostProcessComputePassUtility m_resetPass;
		PostProcessComputePassUtility m_phase1Pass;
		FixedSizeGpuBufferHelper<CullConstants> m_constants;

		GrowableGraphBuffer m_visibleList;
		BufferHandle m_visibleArgs;
		BufferHandle m_bounds;

		ComputeNode* m_buildPyramidNode;
		DepthPyramidBuilder m_pyramidBuilder;
		TextureHandle m_pyramid;
		BufferHandle m_pyramidCounter;
		uint32_t m_pyramidMipCount;
		uvec2 m_depthSize;
		IntVarHandle m_renderResolutionVar;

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
