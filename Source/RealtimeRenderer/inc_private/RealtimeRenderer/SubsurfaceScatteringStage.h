#pragma once

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Math/Math.h>
#include <realtime/subsurfaceTypes.h>

namespace YAPT
{
	class RealtimeSceneResources;

	//scatters RealtimeLightingStage's diffuse lighting in screen space with the materials' Burley diffusion profiles, as a horizontal and a
	//vertical pass (realtime/subsurfaceBlur.comp). Only pixels with a subsurface id are written, and nothing while disabled
	class SubsurfaceScatteringStage final : public RenderStage
	{
	public:

		enum SubsurfaceScatteringStageConnection
		{
			SUBSURFACESCATTERING_STAGE_CONNECTION_SCATTERED_DIFFUSE, //RGBA16 float
			SUBSURFACESCATTERING_STAGE_CONNECTION_DIFFUSE, //input
			SUBSURFACESCATTERING_STAGE_CONNECTION_SHADING_INFO, //input
			SUBSURFACESCATTERING_STAGE_CONNECTION_DEPTH //input
		};

		SubsurfaceScatteringStage(RealtimeSceneResources* sceneResources);
		~SubsurfaceScatteringStage();

		void setEnabled(bool enabled);

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override {};
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		static constexpr uint32_t PassCount = 2; //horizontal, vertical

		//keep in sync with subsurfaceBlur.comp
		struct PushConstants
		{
			uint32_t maxSamplesPerSide;
		};

		struct KernelConstants
		{
			vec4p cdf[SUBSURFACE_KERNEL_CDF_SIZE / 4];
		};

		static float computeKernelCdf(float t);
		void execute(uint32_t passIndex, const RenderGraphNodeExecutionContext& execContext);

		RealtimeSceneResources* m_sceneResources;
		PostProcessComputePassUtility m_passes[PassCount];
		ComputeNode* m_nodes[PassCount];
		TextureHandle m_targets[PassCount];
		FixedSizeGpuBufferHelper<KernelConstants> m_kernelConstants;
		IntVarHandle m_sampleCountVar;
		PushConstants m_pushConstants;
		bool m_enabled;
		uint32_t m_renderWidth;
		uint32_t m_renderHeight;
	};
}
