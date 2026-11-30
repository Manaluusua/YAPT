#ifndef YAPT_SHARED_TONEMAPSTAGE_H
#define YAPT_SHARED_TONEMAPSTAGE_H

#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Renderer/CommonDefines.h>
#include <Gfx/RenderGraph/RenderNode.h>
#include <Gfx/RenderGraph/ComputeNode.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>

namespace YAPT
{
	class TonemapStage final : public RenderStage
	{
	public:

		enum TonemapStageConnection
		{
			TONEMAP_STAGE_CONNECTION_COLOR
		};
		TonemapStage(bool outputDirectlyToSwapchain, ResourceFormat outputFormat);
		~TonemapStage();

		virtual void initialize(const InitializeData& data) override;
		virtual void createNodes() override;
		virtual void shutdown() override;
		virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override;
		virtual void onRenderResolutionChanged(const RenderResolutionDependantResourcesData& data) override;
		virtual JobHandle prepare(const PrepareData& data) override;
		virtual JobHandle update(const UpdateData& data) override;
		virtual void beforeExecute(const ExecuteData& data) override {};

		virtual RenderStageConnection getOutputConnection(size_t id) override;
		virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override;

	private:

		void replicateRenderVars();

		struct histogramConstants
		{
			uvec2p resolution;
			float minEV;
			float pad0;
		};


		struct PrepareExposureInfoData
		{
			vec4p unused;
		};


		struct TonemapConstants
		{
			histogramConstants histogramConstants;
			PrepareExposureInfoData prepareTonemapDataConstants;
			vec4p toeMidShoulderInit;
			vec4p exposureEyeAdaptTime;
			uvec4p operatorEnabled;
		};
		
		struct ExposureInfo
		{
			float exposureMultiplier;
		};

		struct LuminanceHistogramAnalysisResults
		{
			float averageLuminance;
			float minLuminance;
			float maxLuminance;
		};

		void executeClearHistogram(const RenderGraphNodeExecutionContext& execContext);
		void executeGenerateHistogram(const RenderGraphNodeExecutionContext& execContext);
		void executeAnalyzeHistogram(const RenderGraphNodeExecutionContext& execContext);
		void executePrepareTonemapData(const RenderGraphNodeExecutionContext& execContext);
		void executeTonemapping(const RenderGraphNodeExecutionContext& execContext);

		FixedSizeGpuBufferHelper<TonemapConstants> m_tonemapConstants;
		ComputeNode* m_clearHistogramNode;
		PostProcessComputePassUtility m_clearHistogramPass;
		ComputeNode* m_generateHistogramNode;
		PostProcessComputePassUtility m_generateHistogramPass;

		ComputeNode* m_analyzeHistogramNode;
		PostProcessComputePassUtility m_analyzeHistogramPass;

		ComputeNode* m_preparetonemapDataNode;
		PostProcessComputePassUtility m_preparetonemapDataPass;

		RenderNode* m_tonemapNode;
		PostProcessGraphicsPassUtility m_tonemapPass;
		

		TextureHandle m_colorTarget;
		BufferHandle m_histogramBuffer;
		BufferHandle m_luminanceAnalysisResultsBuffer;
		BufferHandle m_exposureInfo;

		uint32_t m_renderWidth;
		uint32_t m_renderHeight;

		bool m_outputToSwapchain;
		ResourceFormat m_outputFormat;
		bool m_isFirstRun;

		struct RendererVars
		{
			FloatVarHandle toe;
			FloatVarHandle mid;
			FloatVarHandle shoulder;
			OptionsVarHandle useAutoExposure;
			FloatVarHandle manualExposure;
			FloatVarHandle eyeAdaptSpeed;
			FloatVarHandle exposureCompensation;
			OptionsVarHandle enable;
		};
		RendererVars m_rendererVars;
	};

	//stages are created and destroyed inside the Renderer module
	RENDERER_MODULE_INTERFACE RenderStage* createTonemapStage(bool outputDirectlyToSwapchain, ResourceFormat outputFormat = ResourceFormat::RGBA8_SRGB);
}
#endif
