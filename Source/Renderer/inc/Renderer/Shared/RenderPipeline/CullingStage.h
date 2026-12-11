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

	class CullingStage;

	struct CullingStageDesc
	{
		const char* name;
		//visible entries whose mask shares a bit with this grow the bounds output, 0 leaves the bounds empty
		uint32_t boundsMask;
		//the entry count is read from the ENTRY_COUNT input (uint at offset 0) and phase 1 is dispatched over the
		//ENTRY_ARGS input (CULL_THREADGROUP_SIZE entries per group), setEntryCount then only gives the capacity
		bool gpuEntryCount;
		//two phase occlusion culling against a depth pyramid of the view:
		//phase 1 tests the frustum survivors against the previous frame's pyramid, the caller draws its visible list,
		//the pyramid is rebuilt from that depth (DEPTH_AFTER_PHASE1), phase 2 retests the occluded ones against it, the
		//caller draws its visible list and the pyramid is rebuilt from the final depth (DEPTH_FINAL) for the next frame
		bool occlusion;
		//single phase occlusion culling against another stage's finished pyramid of this frame (EXTERNAL_DEPTH_PYRAMID input,
		//that stage's DEPTH_PYRAMID output), tested with this stage's own view, which has to be the view the pyramid was built
		//from. The source gives the mip count. Not with occlusion
		const CullingStage* externalPyramidSource;
	};

	//culls generic entries (CullEntryGPU: world AABB, opaque payload, mask) on the GPU, the caller turns the visible
	//payloads into whatever work it needs. One stage per entry source.
	//visible list layout: uint count, 3 uints padding, uint payload[count]. The args outputs dispatch
	//CULL_THREADGROUP_SIZE threads per group over their list.
	class CullingStage final : public RenderStage
	{
	public:

		enum CullingStageConnection
		{
			CULLING_STAGE_CONNECTION_ENTRIES, //input, CULL_ENTRY_SIZE_IN_BYTES strided storage buffer
			CULLING_STAGE_CONNECTION_VISIBLE_PHASE1,
			CULLING_STAGE_CONNECTION_VISIBLE_PHASE1_ARGS,
			CULLING_STAGE_CONNECTION_BOUNDS, //of everything visible after the last phase
			CULLING_STAGE_CONNECTION_ENTRY_COUNT, //input, only with CullingStageDesc::gpuEntryCount
			CULLING_STAGE_CONNECTION_ENTRY_ARGS, //input, only with CullingStageDesc::gpuEntryCount
			CULLING_STAGE_CONNECTION_DEPTH_FINAL, //input, only with CullingStageDesc::occlusion: the view's depth once everything is drawn
			CULLING_STAGE_CONNECTION_DEPTH_PYRAMID, //only with CullingStageDesc::occlusion, R32 float with getDepthPyramidMipCount() mips
			CULLING_STAGE_CONNECTION_DEPTH_AFTER_PHASE1, //input, only with CullingStageDesc::occlusion: the depth with phase 1 drawn
			CULLING_STAGE_CONNECTION_VISIBLE_PHASE2, //only with CullingStageDesc::occlusion
			CULLING_STAGE_CONNECTION_VISIBLE_PHASE2_ARGS, //only with CullingStageDesc::occlusion
			CULLING_STAGE_CONNECTION_EXTERNAL_DEPTH_PYRAMID //input, only with CullingStageDesc::externalPyramidSource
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
		//viewProjEngine gives the frustum planes, viewProjRaster (RenderView::getViewProjectionRaster, reversed-Z) projects
		//to the depth buffer the pyramid is built from
		RENDERER_MODULE_INTERFACE void setMainView(const mat4& viewProjEngine, const mat4& viewProjRaster, uint32_t includeMask);
		RENDERER_MODULE_INTERFACE void setFrustumCullingEnabled(bool enabled);
		//with CullingStageDesc::occlusion, off sends every frustum survivor through phase 1 (the pyramid is still built). The same
		//for the external pyramid test
		RENDERER_MODULE_INTERFACE void setOcclusionEnabled(bool enabled);
		//the previous frame's pyramid no longer matches the view, e.g. after a camera cut: phase 1 skips the occlusion test once
		RENDERER_MODULE_INTERFACE void invalidateHistory();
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

		struct Phase1Slots
		{
			size_t entryCount;
			size_t entryArgs;
			size_t pyramid;
			size_t occluded;
			size_t occludedArgs;
		};

		void executeReset(const RenderGraphNodeExecutionContext& execContext);
		void executePhase1(const RenderGraphNodeExecutionContext& execContext);
		void executePhase2(const RenderGraphNodeExecutionContext& execContext);
		void executeBuildPyramid(size_t index, const RenderGraphNodeExecutionContext& execContext);
		void updateStats();
		uvec2 getRenderResolution();
		RenderGraphNode* getBoundsNode();

		char m_name[64];
		uint32_t m_boundsMask;
		bool m_gpuEntryCount;
		bool m_occlusion;
		const CullingStage* m_externalPyramidSource;

		ComputeNode* m_resetNode;
		ComputeNode* m_phase1Node;
		ComputeNode* m_phase2Node;
		ComputeNode* m_buildPyramidNodes[2];
		Phase1Slots m_phase1Slots;
		PostProcessComputePassUtility m_resetPass;
		PostProcessComputePassUtility m_phase1Pass;
		PostProcessComputePassUtility m_phase2Pass;
		FixedSizeGpuBufferHelper<CullConstants> m_constants;

		GrowableGraphBuffer m_visibleList;
		GrowableGraphBuffer m_visibleList2;
		GrowableGraphBuffer m_occludedList;
		BufferHandle m_visibleArgs;
		BufferHandle m_visibleArgs2;
		BufferHandle m_occludedArgs;
		BufferHandle m_bounds;

		uint32_t m_entryCount;
		CullViewGPU m_mainView;
		bool m_frustumEnabled;
		bool m_occlusionEnabled;
		bool m_historyValid;
		//_DEBUG.Culling.Freeze as setMainView saw it this frame
		bool m_viewFrozen;
		//frozen with a valid pyramid: it keeps the frozen view's depth, see update()
		bool m_skipPyramidBuilds;

		DepthPyramidBuilder m_pyramidBuilders[2];
		TextureHandle m_pyramid;
		BufferHandle m_pyramidCounter;
		uint32_t m_pyramidMipCount;
		uvec2 m_depthSize;
		IntVarHandle m_renderResolutionVar;

		OptionsVarHandle m_freezeVar;
		OptionsVarHandle m_logStatsVar;

		BufferHandle m_statsReadback;
		FenceHandle m_statsFence;
		uint64_t m_lastStatsFrame;
	};

	RENDERER_MODULE_INTERFACE CullingStage* createCullingStage(const CullingStageDesc& desc);
}
#endif
