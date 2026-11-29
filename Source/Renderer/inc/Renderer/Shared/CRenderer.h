#pragma once
#include <Common/RCObjectPtr.h>
#include <Renderer/CommonDefines.h>
#include <Common/JobSystem.h>
#include <Common/ArenaAllocator.h>
#include <Renderer/Renderer.h>
#include <Renderer/Shared/MeshManager.h>
#include <Renderer/Shared/MaterialManager.h>
#include <Renderer/Shared/RenderObjectManager.h>
#include <Gfx/GfxApi.h>
#include <Renderer/Shared/Utility/ShaderLoader.h>
#include <Renderer/Shared/CRendererConfiguration.h>
#include <Renderer/Shared/RenderView.h>
#include <thread>
#include <condition_variable>
#include <mutex>

#define RVARNAME_RENDER_RESOLUTION "Generic.RenderResolution"
#define RVARNAME_SKYBOX "World.Skycube"
#define RVARNAME_ENV_INTENSITY_SCALE "World.EnvIntensityScale"

#define RVARNAME_CAMERA_APERTURE_RADIUS "Camera.ApertureRadius"
#define RVARNAME_CAMERA_FOCUS_DISTANCE "Camera.FocusDistance"

#define RVARNAME_ACTIVE_RENDERPIPELINE "RenderPipeline"
#define RVARNAME_REALTIME_DEBUG_VIEW "Realtime.DebugView"
#define RVARNAME_REGULARIZE_AFTER_VERTICES "Firefly.RegularizeAfterVertices"
#define RVARNAME_FIREFLY_CLAMP_SCALE "Firefly.FireflyClampScale"
#define RVARNAME_FIREFLY_CLAMP_RELAX_POWER "Firefly.FireflyClampRelaxPower"
#define RVARNAME_KILL_NAN_SAMPLES "Firefly.KillNaNSamples"
#define RVARNAME_DENOISE_MODE "Denoise.Mode"
#define RVARNAME_DENOISE_DEPTH_SIGMA_SCALE "Denoise.DepthSigmaScale"
#define RVARNAME_DENOISE_NORMAL_SIGMA "Denoise.NormalSigma"
#define RVARNAME_DENOISE_MATERIAL_DIFFERENCE_SIGMA "Denoise.MaterialDiffSigma"
#define RVARNAME_DENOISE_COLOR_DIFFERENCE_SIGMA "Denoise.ColorDiffSigma"
#define RVARNAME_DENOISE_FEATURE_VARIANCE_SCALE "Denoise.FeatureVarianceScale"
#define RVARNAME_DENOISE_FEATURE_PREFILTER "Denoise.FeaturePrefilter"
#define RVARNAME_ACCUMULATION_DISABLE "_DEBUG.Accumulation.Disable"
#define RVARNAME_ACCUMULATION_MAX_FRAMES "_DEBUG.Accumulation.MaxFrames"
#define RVARNAME_DEBUG_BDPT_LIGHTPATHNODES "_DEBUG.BDPT.EffectiveLightPathNodes"
#define RVARNAME_DEBUG_BDPT_CAMERAPATHNODES "_DEBUG.BDPT.EffectiveCameraPathNodes"

#define RVARNAME_TONEMAP_ENABLE "Tonemap.Enable"
#define RVARNAME_TONEMAP_TOE "Tonemap.Toe"
#define RVARNAME_TONEMAP_MID "Tonemap.Mid"
#define RVARNAME_TONEMAP_SHOULDER "Tonemap.Shoulder"
#define RVARNAME_TONEMAP_USE_AUTOEXPOSURE "Tonemap.UseAutoExposure"
#define RVARNAME_TONEMAP_MANUALEXPOSURE "Tonemap.ManualExposure"
#define RVARNAME_TONEMAP_EXPOSURE_COMPENSATION "Tonemap.ExposureCompensation"
#define RVARNAME_TONEMAP_EYE_ADAPT_SPEED "Tonemap.EyeAdaptationSpeed"


namespace YAPT
{
	class CoreRenderResourcesUtility;
	class RenderPipelineManager;
	class TextureImpl;
	class BufferImpl;
	class BindlessTextureManager;
	class BindlessBufferManager;
	class LightManager;
	class ReadbackManager;
	class RendererCache;
	class MeshletBuildService;

	using RendererFrameAllocator = ArenaAllocator;

	class CRenderer : public Renderer
	{
	public:

		CRenderer();
		virtual ~CRenderer() override;

		//ICRenderer
		virtual void prepare() final;
		virtual void render(const RenderParameters& renderParams) final;
		virtual bool initialize(const RendererInitializeConfig& config) final;
		virtual bool setRenderOutputToSurface(const WindowSurfaceDefinition& windowSurface) final;
		virtual void resetRenderOutput() final;
		
		virtual Texture* createTexture(const char* name, ResourceDimension dimensions, ResourceFormat format, ResourceUsage resourceUsage, uint32_t width, uint32_t height, uint32_t mips = 1, uint32_t depthOrSlices = 1) final;
		virtual Buffer* createBuffer(const char* name, ResourceUsage resourceUsage, size_t size) final;

		virtual ReadbackHandle readback(ReadbackTarget target) final;

		virtual Mesh* createMesh(const VertexBufferLayout* layouts, size_t numberOfVertexBufferLayouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices) final;
		virtual Material* createMaterial() final;
		virtual RenderObject* createRenderObject() final;
		virtual Light* createLight(LightType type) final;

		virtual MeshletBuildResult* buildMeshlets(const MeshletBuildInput& input) final;
		virtual void buildMeshletsAsync(const MeshletAsyncBuildRequest& request) final;
		virtual bool hasPendingMeshletBuilds() const final;

		virtual RendererConfiguration* getRendererConfiguration() final;

		RENDERER_MODULE_INTERFACE GfxApiHandle getGfxHandle();
		RENDERER_MODULE_INTERFACE CoreRenderResourcesUtility* getCoreResources();
		RENDERER_MODULE_INTERFACE ShaderLoader* getShaderLoader();

		RENDERER_MODULE_INTERFACE size_t getPipelineLength() const;

		RENDERER_MODULE_INTERFACE const RenderView& getCurrentRenderView() const;
		RENDERER_MODULE_INTERFACE MeshManager& getMeshManager();
		RENDERER_MODULE_INTERFACE MaterialManager& getMaterialManager();
		RENDERER_MODULE_INTERFACE RenderObjectManager& getRenderObjectManager();

		void textureToBeCreated(TextureDesc& desc);
		void textureCreated(TextureImpl* t);
		void textureReleased(TextureImpl* t);

		void bufferToBeCreated(BufferDesc& desc);
		void bufferCreated(BufferImpl* t);
		void bufferReleased(BufferImpl* t);

		RENDERER_MODULE_INTERFACE BindlessTextureManager* getTextureManager();
		RENDERER_MODULE_INTERFACE BindlessBufferManager* getBufferManager();
		RENDERER_MODULE_INTERFACE LightManager* getLightManager();
		RENDERER_MODULE_INTERFACE CRendererConfiguration& getConcreteRendererConfiguration();

		RENDERER_MODULE_INTERFACE uint64_t getFrameIndex() const;

		//bumped on every frame whose view or projection differs from the previous frame's
		RENDERER_MODULE_INTERFACE uint64_t getViewVersion() const;

		JobSystem& getJobSystem() { return m_jobSystem; }
		RendererFrameAllocator& getRenderFrameAllocator() { return m_perFrameAllocator; }

		RENDERER_MODULE_INTERFACE RendererCache& getRendererCache();

		RENDERER_MODULE_INTERFACE float getFrameDeltaInSeconds() const;

	private:

		void initVariables();

		void deinit();

		static void renderLoopEntry(CRenderer* CRenderer);
		void renderLoop();
		void waitForRenderThreadIdle();
		void executeFrame();

		const size_t m_pipelineLength = 3;
		uint64_t m_frameIndex;

		GfxApiHandle m_gfxHandle;
		SwapChainHandle m_swapChain;

		RenderView* m_currentRenderView;
		
		MeshManager* m_meshMngr;
		MaterialManager* m_materialMngr;
		RenderObjectManager* m_renderObjectManager;
		LightManager* m_lightManager;
		BindlessTextureManager* m_textureManager;
		BindlessBufferManager* m_bufferManager;

		RenderPipelineManager* m_renderPipelineMngr;
		CoreRenderResourcesUtility* m_coreResourcesUtility;
		ShaderLoader* m_shaderLoader;

		RendererCache* m_rendererCache;
		MeshletBuildService* m_meshletBuildService;
		ReadbackManager* m_readbackManager;

		CRendererConfiguration m_rendererConfig;

		JobSystem m_jobSystem;
		RendererFrameAllocator m_perFrameAllocator;

		std::thread m_renderWorkerThread;
		std::condition_variable m_renderWorkerCondition;
		std::mutex m_renderWorkerMutex;

		float m_frameDeltaInSeconds;

		bool m_renderWorkPending;
		bool m_shutDownRequested;
		uint64_t m_viewVersion = 0;
	};
}
