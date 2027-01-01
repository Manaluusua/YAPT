#include <Renderer/Shared/CRenderer.h>
#include <cullingTypes.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/MeshProxy.h>
#include <Renderer/Shared/MaterialProxy.h>
#include <Renderer/Shared/RenderObjectProxy.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/PoseSlotProxy.h>
#include <Renderer/Shared/TextureImpl.h>
#include <Renderer/Shared/BufferImpl.h>
#include <Renderer/Shared/Utility/CoreRenderResourcesUtility.h>
#include <Renderer/Shared/Utility/ShaderLibrary.h>
#include <Renderer/Shared/RenderPipeline/RenderPipelineManager.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/LightManager.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Renderer/Shared/LightProxy.h>
#include <Renderer/Shared/ReadBackManager.h>
#include <Renderer/Shared/RendererCache.h>
#include <Renderer/Shared/Meshlets/MeshletBuildService.h>
#include <Renderer/Shared/GpuProfiler.h>
#include <Renderer/Shared/SyncPointCheck.h>
#include <Common/DynamicLibrary.h>
#include <Common/Profiler.h>

#define MAX_BINDLESS_TEXTURES_COUNT 0xFFFF
#define MAX_BINDLESS_BUFFERS_COUNT 0xFFFF

constexpr static uint32_t MAX_NUMBER_RENDERJOBS_PER_FRAME = 2048;
constexpr static uint32_t RESERVED_NUMBER_OF_DEPS_PER_JOB = 8;
constexpr static size_t PER_FRAME_ALLOCATOR_CAPACITY_IN_BYTES = 0xFFFFFF;

namespace
{
	template<typename T>
	void commitChangesFunc(void* ptr)
	{
		YAPT_RENDERER_INTERNAL_WORK();
		static_cast<T*>(ptr)->commitChanges();
	}
}


namespace YAPT
{
	Renderer* createRenderer()
	{
		return new CRenderer;
	}
	void destroyRenderer(Renderer* renderer)
	{
		delete renderer;
	}

	CRenderer::CRenderer() :
		m_gfxHandle(YAPT_NULL_HANDLE),
		m_swapChain(YAPT_NULL_HANDLE),
		m_renderPipelineMngr(nullptr),
		m_coreResourcesUtility(nullptr),
		m_shaderLibrary(nullptr),
		m_rendererCache(nullptr),
		m_meshletBuildService(nullptr),
		m_renderWorkPending(false),
		m_shutDownRequested(false),
		m_currentRenderView(nullptr),
		m_perFrameAllocator(PER_FRAME_ALLOCATOR_CAPACITY_IN_BYTES),
		m_frameDeltaInSeconds(0.f)
	{

	}
	CRenderer::~CRenderer()
	{
		deinit();
	}

	//ICRenderer
	void CRenderer::prepare()
	{
		YAPT_SYNC_POINT();
		Gfx::prepare(m_gfxHandle);
	}



	void CRenderer::render(const RenderParameters& renderParams)
	{
		YAPT_SYNC_POINT();
		YAPT_PROFILE_FUNCTION();
		// same as the caller uploading and setting the submeshes right before this call
		m_meshletBuildService->applyCompleted();

		waitForRenderThreadIdle();

		handOverQueuedPipelines();

		{
			if (m_currentRenderView->getView() != renderParams.view || m_currentRenderView->getProjection() != renderParams.projection)
			{
				++m_viewVersion;
			}


			m_currentRenderView->setView(renderParams.view);
			m_currentRenderView->setProjection(renderParams.projection);
			m_currentRenderView->setNearFar(renderParams.nearFar);


			m_frameDeltaInSeconds = renderParams.frameDeltaInSeconds;
		}

		Gfx::renderBegin(m_gfxHandle);

		//before the commits: they can release the last reference to a buffer or texture whose descriptor is still waiting to be written
		m_textureManager->flush();
		m_bufferManager->flush();
		m_poseSlotManager->releaseUnusedMemory();

		JobHandle replicateChangesHandles[7];
		replicateChangesHandles[0] = m_jobSystem.submit(commitChangesFunc<MeshManager>, m_meshMngr);
		replicateChangesHandles[1] = m_jobSystem.submit(commitChangesFunc<MaterialManager>, m_materialMngr);
		replicateChangesHandles[2] = m_jobSystem.submit(commitChangesFunc<PoseSlotManager>, m_poseSlotManager, replicateChangesHandles, 1); //depends on mesh manager changes
		replicateChangesHandles[3] = m_jobSystem.submit(commitChangesFunc<RenderObjectManager>, m_renderObjectManager, replicateChangesHandles, 3); //depends on mesh, material and pose slot manager changes
		replicateChangesHandles[4] = m_jobSystem.submit(commitChangesFunc<ReadbackManager>, m_readbackManager);
		replicateChangesHandles[5] = m_jobSystem.submit(commitChangesFunc<CRendererConfiguration>, &m_rendererConfig);
		replicateChangesHandles[6] = m_jobSystem.submit(commitChangesFunc<LightManager>, m_lightManager);

		m_jobSystem.wait(m_jobSystem.submit(nullptr, nullptr, replicateChangesHandles, countOf(replicateChangesHandles)));

		{
			std::unique_lock<std::mutex> lock(m_renderWorkerMutex);
			m_renderWorkPending = true;
		}

		m_renderWorkerCondition.notify_one();

		YAPT_PROFILE_FRAME();
	}


	void CRenderer::assertSubmittingThread() const
	{
		assert(m_submittingThread == std::this_thread::get_id() && "render pipeline registration and queueing only from the thread calling render");
	}

	RendererVariable* CRenderer::registeredVariable(const char* name, RendererVariableType type)
	{
		RendererVariable* var = m_rendererConfig.getRendererVariable(name);
		return var != nullptr && var->getType() == type ? var : nullptr;
	}

	bool CRenderer::canRegisterVariable(const char* name, RendererVariableType type, size_t count)
	{
		RendererVariable* existing = m_rendererConfig.getRendererVariable(name);
		if (existing == nullptr) return true;

		bool compatible = existing->getType() == type;
		if (compatible && type == RendererVariableType::FLOAT) compatible = existing->as<RenderVariableFloat>()->getComponentCount() == count;
		if (compatible && type == RendererVariableType::INT) compatible = existing->as<RenderVariableInt>()->getComponentCount() == count;
		if (compatible && type == RendererVariableType::OPTIONS) compatible = existing->as<RenderVariableOptions>()->getOptionsCount() == count;
		if (!compatible)
		{
			//not fatal, the request comes from a script
			YAPT_LOG_ERROR("Renderer variable %s is already registered with a different type, component count or option count", name);
		}
		return compatible;
	}

	RendererVariable* CRenderer::registerOptionsVariable(const char* name, uint32_t defaultOption, const char* const* options, size_t optionCount)
	{
		assertSubmittingThread();
		//stages look variables up from the render thread when they initialize
		waitForRenderThreadIdle();
		if (!canRegisterVariable(name, RendererVariableType::OPTIONS, optionCount)) return nullptr;
		m_rendererConfig.registerOptions(name, defaultOption, options, optionCount);
		return registeredVariable(name, RendererVariableType::OPTIONS);
	}

	RendererVariable* CRenderer::registerFloatVariable(const char* name, uint32_t componentCount, const float* defaultValue, const float* min, const float* max)
	{
		assertSubmittingThread();
		waitForRenderThreadIdle();
		if (!canRegisterVariable(name, RendererVariableType::FLOAT, componentCount)) return nullptr;
		m_rendererConfig.registerFloat(name, componentCount, defaultValue, min, max);
		return registeredVariable(name, RendererVariableType::FLOAT);
	}

	RendererVariable* CRenderer::registerIntVariable(const char* name, uint32_t componentCount, const int32_t* defaultValue, const int32_t* min, const int32_t* max)
	{
		assertSubmittingThread();
		waitForRenderThreadIdle();
		if (!canRegisterVariable(name, RendererVariableType::INT, componentCount)) return nullptr;
		m_rendererConfig.registerInt(name, componentCount, defaultValue, min, max);
		return registeredVariable(name, RendererVariableType::INT);
	}

	bool CRenderer::registerRenderPipelineType(const char* name, RenderPipelineFactoryFn factory, void* userData, const char* const* variables, size_t variableCount)
	{
		assertSubmittingThread();
		for (const RegisteredPipelineType& type : m_pipelineTypes)
		{
			if (type.name == name)
			{
				YAPT_LOG_ERROR("Render pipeline type %s is already registered", name);
				return false;
			}
		}
		RegisteredPipelineType type = { name, factory, userData };
		type.variables.assign(variables, variables + variableCount);
		m_pipelineTypes.push_back(std::move(type));
		return true;
	}

	size_t CRenderer::getRegisteredRenderPipelineTypeCount() const
	{
		return m_pipelineTypes.size();
	}

	const char* CRenderer::getRegisteredRenderPipelineTypeName(size_t index) const
	{
		return index < m_pipelineTypes.size() ? m_pipelineTypes[index].name.c_str() : nullptr;
	}

	size_t CRenderer::getRenderPipelineVariableCount(size_t typeIndex) const
	{
		return typeIndex < m_pipelineTypes.size() ? m_pipelineTypes[typeIndex].variables.size() : 0;
	}

	const char* CRenderer::getRenderPipelineVariable(size_t typeIndex, size_t index) const
	{
		return index < getRenderPipelineVariableCount(typeIndex) ? m_pipelineTypes[typeIndex].variables[index].c_str() : nullptr;
	}

	RCPtr<RenderPipeline> CRenderer::createRenderPipeline(const char* typeName)
	{
		assertSubmittingThread();
		for (const RegisteredPipelineType& type : m_pipelineTypes)
		{
			if (type.name == typeName)
			{
				//the creation reference stays with the renderer
				RenderPipeline* pipeline = type.factory(type.userData);
				if (pipeline == nullptr) return nullptr;
				m_livePipelines.push_back(pipeline);
				return RCPtr<RenderPipeline>(pipeline);
			}
		}
		YAPT_LOG_ERROR("Unknown render pipeline type %s", typeName);
		return nullptr;
	}

	void CRenderer::queueRenderPipeline(RenderPipeline* pipeline, const RenderPipelineQueueParams& params)
	{
		assertSubmittingThread();
		if (pipeline == nullptr) return;
		if (m_pendingFrameCount >= MAX_QUEUED_PIPELINES)
		{
			YAPT_LOG_ERROR("More than %zu render pipelines queued for a frame, dropping the rest", MAX_QUEUED_PIPELINES);
			return;
		}
		m_pendingFrame[m_pendingFrameCount].pipeline = pipeline;
		m_pendingFrame[m_pendingFrameCount].params = params;
		++m_pendingFrameCount;
	}

	void CRenderer::handOverQueuedPipelines()
	{
		//the render thread is idle here, last frame's references are dropped on this thread so it never deletes a pipeline
		for (size_t i = 0; i < m_renderFrameCount; ++i)
		{
			m_renderFrame[i].pipeline = nullptr;
		}

		RenderPipelineManager::FrameEntry entries[MAX_QUEUED_PIPELINES];
		RenderPipeline* output = nullptr;
		size_t outputCount = 0;
		for (size_t i = 0; i < m_pendingFrameCount; ++i)
		{
			m_renderFrame[i] = m_pendingFrame[i];
			m_pendingFrame[i].pipeline = nullptr;
			entries[i] = { m_renderFrame[i].pipeline.get(), m_renderFrame[i].params.order };
			if (m_renderFrame[i].params.isOutput)
			{
				output = m_renderFrame[i].pipeline.get();
				++outputCount;
			}
		}
		m_renderFrameCount = m_pendingFrameCount;
		m_pendingFrameCount = 0;
		if (outputCount > 1)
		{
			YAPT_LOG_WARNING("%zu render pipelines queued as output, using the last one", outputCount);
		}

		size_t kept = 0;
		for (size_t i = 0; i < m_livePipelines.size(); ++i)
		{
			RenderPipeline* pipeline = m_livePipelines[i];
			if (pipeline->getReferenceCount() == 1)
			{
				m_renderPipelineMngr->retirePipeline(pipeline, m_frameIndex);
			}
			else
			{
				m_livePipelines[kept++] = pipeline;
			}
		}
		m_livePipelines.resize(kept);

		m_renderPipelineMngr->setFrame(entries, m_renderFrameCount, output);
	}

	void CRenderer::releasePipelines()
	{
		for (size_t i = 0; i < m_renderFrameCount; ++i)
		{
			m_renderFrame[i].pipeline = nullptr;
		}
		for (size_t i = 0; i < m_pendingFrameCount; ++i)
		{
			m_pendingFrame[i].pipeline = nullptr;
		}
		m_renderFrameCount = 0;
		m_pendingFrameCount = 0;

		//already shut down by the pipeline manager, whatever is still referenced from outside is deleted with its last reference
		for (RenderPipeline* pipeline : m_livePipelines)
		{
			pipeline->Release();
		}
		m_livePipelines.clear();
	}

	void CRenderer::waitForRenderThreadIdle()
	{
		YAPT_PROFILE_FUNCTION();
		std::unique_lock<std::mutex> lock(m_renderWorkerMutex);
		if (m_renderWorkPending)
		{
			m_renderWorkerCondition.wait(lock, [this] {return !m_renderWorkPending; });
		}

	}

	bool CRenderer::initialize(const RendererInitializeConfig& config)
	{

		assert(m_gfxHandle == YAPT_NULL_HANDLE);
		m_submittingThread = std::this_thread::get_id();
		YAPT_SET_SUBMITTING_THREAD();

		const wchar_t* gfxModuleName = config.graphicsBackend == GraphicsBackend::Vulkan ? L"GfxVk.dll" : L"GfxDx12.dll";
		HMODULE gfxModule = loadLibraryNextToModule(reinterpret_cast<const void*>(&createRenderer), gfxModuleName);
		if (gfxModule == nullptr)
		{
			YAPT_LOG_ERROR("Failed to load the graphics backend %ls next to the renderer (error %lu)", gfxModuleName, GetLastError());
			return false;
		}
		YaptCreateGfxApiFunction createGfxApi = reinterpret_cast<YaptCreateGfxApiFunction>(GetProcAddress(gfxModule, YAPT_CREATE_GFX_API_FUNCTION_NAME));
		if (createGfxApi == nullptr)
		{
			YAPT_LOG_ERROR("%ls does not export %s", gfxModuleName, YAPT_CREATE_GFX_API_FUNCTION_NAME);
			FreeLibrary(gfxModule);
			return false;
		}
		m_gfxModule = gfxModule;

		GfxApiInitConfig init;
		init.pipelineLength = getPipelineLength();
		init.renderSurfaceHandle = config.renderSurfaceHandle;
		init.enableGPUDebugCapture = config.enableGPUDebugCapture;

		m_gfxHandle = Gfx::createGfxApiHandle(createGfxApi, init);

		m_frameIndex = 0;

		if (m_gfxHandle == YAPT_NULL_HANDLE)
		{
			FreeLibrary(gfxModule);
			m_gfxModule = nullptr;
			return false;
		}

		YAPT_LOG_DEBUG("Ray queries in compute and fragment shaders are %s", Gfx::isInlineRaytracingSupported(m_gfxHandle) ? "supported" : "not supported");

		m_gpuProfiler = new GpuProfiler(m_gfxHandle, config.graphicsBackend);
		m_rendererCache = new RendererCache(config.cache);
		m_meshletBuildService = new MeshletBuildService(*m_rendererCache);
		
		initVariables();
		m_jobSystem.init(MAX_NUMBER_RENDERJOBS_PER_FRAME, RESERVED_NUMBER_OF_DEPS_PER_JOB, 8);
		//start render thread
		m_renderWorkerThread = std::thread(CRenderer::renderLoopEntry, this);

		m_coreResourcesUtility = new CoreRenderResourcesUtility(this);

		m_shaderLibrary = new ShaderLibrary(m_gfxHandle);
		{
			//the renderer's own stages (tonemap, copy, swapchain), pipeline modules add their roots and definitions when they load
			const char* rendererShaderRoot = "shaders/Renderer";
			m_shaderLibrary->addShaderSourceDirectory(rendererShaderRoot);
			if (!m_shaderLibrary->loadPipelineDefinitions("postProcessPipelineDefinitions.json", rendererShaderRoot) ||
				!m_shaderLibrary->loadPipelineDefinitions("cullingPipelineDefinitions.json", rendererShaderRoot) ||
				!m_shaderLibrary->loadPipelineDefinitions("utilityPipelineDefinitions.json", rendererShaderRoot) ||
				!m_shaderLibrary->loadPipelineDefinitions("skinningPipelineDefinitions.json", rendererShaderRoot))
			{
				YAPT_LOG_ERROR("Failed to load the renderer's shader pipeline definitions from %s", rendererShaderRoot);
			}
		}

		m_meshMngr = new MeshManager(getGfxHandle());
		m_materialMngr = new MaterialManager;
		m_poseSlotManager = new PoseSlotManager(this);
		m_renderObjectManager = new RenderObjectManager(getGfxHandle(), *m_meshMngr, *m_materialMngr, *m_poseSlotManager);
		m_textureManager = new BindlessTextureManager(this);
		m_textureManager->init(MAX_BINDLESS_TEXTURES_COUNT);
		m_bufferManager = new BindlessBufferManager(this);
		m_bufferManager->init(MAX_BINDLESS_BUFFERS_COUNT);

		m_lightManager = new LightManager(this);

		m_sceneGpuData = new SceneGpuData();
		m_sceneGpuData->init(this);

		m_currentRenderView = new RenderView(m_gfxHandle);

		RenderPipeline::InitializeContext initContext;
		initContext.renderer = this;

		m_renderPipelineMngr = new RenderPipelineManager();
		m_renderPipelineMngr->initialize(initContext);

		m_readbackManager = new ReadbackManager(*this);

		return true;
	}

	void CRenderer::deinit()
	{
		if (m_gfxHandle == YAPT_NULL_HANDLE) return;

		//the frame being recorded still needs the job system
		waitForRenderThreadIdle();

		if (m_meshletBuildService)
		{
			m_meshletBuildService->shutdown();
		}

		m_jobSystem.deinit();
		//First shutdown the (highlevel) renderthread
		{
			std::unique_lock<std::mutex> lock(m_renderWorkerMutex);
			m_shutDownRequested = true;
			m_renderWorkerCondition.notify_all();
		}
		
		m_renderWorkerThread.join();

		if (m_gfxHandle != YAPT_NULL_HANDLE)
		{
			Gfx::waitForDeviceIdle(m_gfxHandle);
		}

		delete m_gpuProfiler;
		m_gpuProfiler = nullptr;

		if (m_renderPipelineMngr)
		{
			m_renderPipelineMngr->shutdown();
			delete m_renderPipelineMngr;
			m_renderPipelineMngr = nullptr;
		}
		releasePipelines();

		if (m_sceneGpuData)
		{
			m_sceneGpuData->shutdown();
			delete m_sceneGpuData;
			m_sceneGpuData = nullptr;
		}

 		m_rendererConfig.clear();

		m_renderObjectManager->commitChanges();
		m_poseSlotManager->commitChanges();
		m_meshMngr->commitChanges();
		m_materialMngr->commitChanges();
		m_readbackManager->commitChanges();
		m_lightManager->commitChanges();

		delete m_lightManager;
		m_lightManager = nullptr;
		delete m_currentRenderView;
		m_currentRenderView = nullptr;
		delete m_renderObjectManager;
		m_renderObjectManager = nullptr;
		delete m_poseSlotManager;
		m_poseSlotManager = nullptr;
		delete m_meshMngr;
		m_meshMngr = nullptr;
		delete m_materialMngr;
		m_materialMngr = nullptr;
		delete m_shaderLibrary;
		m_shaderLibrary = nullptr;
		delete m_readbackManager;
		m_readbackManager = nullptr;
		
		if (m_coreResourcesUtility)
		{
			delete m_coreResourcesUtility;
			m_coreResourcesUtility = nullptr;
		}

		delete m_meshletBuildService;
		m_meshletBuildService = nullptr;

		if (m_rendererCache)
		{
			m_rendererCache->logStatistics();
			delete m_rendererCache;
			m_rendererCache = nullptr;
		}

		delete m_textureManager;
		delete m_bufferManager;

		if (m_gfxHandle != YAPT_NULL_HANDLE)
		{
			Gfx::waitForDeviceIdle(m_gfxHandle);

			if (m_swapChain != YAPT_NULL_HANDLE)
			{
				Gfx::destroySwapChain(m_gfxHandle, m_swapChain);
			}

			Gfx::destroyGfxApiHandle(m_gfxHandle);
			m_gfxHandle = YAPT_NULL_HANDLE;
		}

		if (m_gfxModule != nullptr)
		{
			FreeLibrary(static_cast<HMODULE>(m_gfxModule));
			m_gfxModule = nullptr;
		}

		

	}

	bool CRenderer::setRenderOutputToSurface(const WindowSurfaceDefinition& windowSurface)
	{
		resetRenderOutput();
		m_swapChain = Gfx::createSwapChain(m_gfxHandle, windowSurface);
		return m_swapChain != YAPT_NULL_HANDLE;
	}
	void CRenderer::resetRenderOutput()
	{
		waitForRenderThreadIdle();
		Gfx::waitForDeviceIdle(m_gfxHandle);
		if (m_swapChain != YAPT_NULL_HANDLE)
		{
			Gfx::destroySwapChain(m_gfxHandle, m_swapChain);
			m_swapChain = YAPT_NULL_HANDLE;
		}
	}

	Texture* CRenderer::createTexture(const char* name, ResourceDimension dimensions, ResourceFormat format, ResourceUsage resourceUsage, uint32_t width, uint32_t height, uint32_t mips, uint32_t depthOrSlices)
	{
		YAPT_RENDERER_CALL();
		TextureDesc desc(dimensions, format, resourceUsage, width, height, mips, depthOrSlices, MemoryType::DEFAULT);
		textureToBeCreated(desc);

		TextureImpl* tex = new TextureImpl(desc, this);
		ResourceStateDescription state{ RESOURCE_USAGE_COPY_DESTINATION, ACCESS_FLAGS_WRITE, SHADERSTAGE_NONE };
		TextureHandle texHandle = Gfx::createTexture(getGfxHandle(), tex->getDesc(), state, name);
		tex->setResourceHandle(texHandle);

		if (!textureCreated(tex))
		{
			tex->Release();
			return nullptr;
		}

		return tex;
	}

	Buffer* CRenderer::createBuffer(const char* name, ResourceUsage resourceUsage, size_t size)
	{
		YAPT_RENDERER_CALL();
		BufferDesc desc(resourceUsage, size, MemoryType::DEFAULT);
		bufferToBeCreated(desc);

		BufferImpl* buf = new BufferImpl(desc, this);
		ResourceStateDescription state{ RESOURCE_USAGE_COPY_DESTINATION, ACCESS_FLAGS_WRITE, SHADERSTAGE_NONE };
		BufferHandle bufHandle = Gfx::createBuffer(getGfxHandle(), buf->getDesc(), state, name);
		buf->setResourceHandle(bufHandle);

		if (!bufferCreated(buf))
		{
			buf->Release();
			return nullptr;
		}

		return buf;
	}

	ReadbackHandle CRenderer::readback(ReadbackTarget target)
	{
		YAPT_RENDERER_CALL();
		return m_readbackManager->readback(target);

	}

	Mesh* CRenderer::createMesh(const VertexBufferLayout* layouts, size_t numberOfVertexBufferLayouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices)
	{
		return m_meshMngr->createMesh(layouts, numberOfVertexBufferLayouts, vertexCount, submeshCount, use16BitIndices);
	}
	Material* CRenderer::createMaterial()
	{
		return m_materialMngr->createMaterial();
	}
	RenderObject* CRenderer::createRenderObject()
	{
		return m_renderObjectManager->createRenderObject();
	}
	Light* CRenderer::createLight(LightType type)
	{
		return m_lightManager->createLight(type);
	}
	PoseSlot* CRenderer::createPoseSlot(Mesh* const* meshes, size_t meshCount, size_t jointCount)
	{
		YAPT_RENDERER_CALL_SUBMITTING_THREAD();
		return m_poseSlotManager->createPoseSlot(meshes, meshCount, jointCount);
	}

	MeshletBuildResult* CRenderer::buildMeshlets(const MeshletBuildInput& input)
	{
		MeshletBuildData data;
		if (!MeshletBuilder::buildCached(*m_rendererCache, input, data))
		{
			return nullptr;
		}
		return new CMeshletBuildResult(std::move(data));
	}

	void CRenderer::buildMeshletsAsync(const MeshletAsyncBuildRequest& request)
	{
		YAPT_RENDERER_CALL();
		m_meshletBuildService->submit(request);
	}

	bool CRenderer::hasPendingMeshletBuilds() const
	{
		return m_meshletBuildService->hasPending();
	}

	void CRenderer::textureToBeCreated(TextureDesc& d)
	{
		m_textureManager->textureToBeCreated(d);
	}

	bool CRenderer::textureCreated(TextureImpl* t)
	{
		return m_textureManager->textureCreated(t);
	}

	void CRenderer::textureReleased(TextureImpl* t)
	{
		m_textureManager->textureReleased(t);
	}

	void CRenderer::bufferToBeCreated(BufferDesc& d)
	{
		m_bufferManager->bufferToBeCreated(d);
	}

	bool CRenderer::bufferCreated(BufferImpl* t)
	{
		return m_bufferManager->bufferCreated(t);
	}

	void CRenderer::bufferReleased(BufferImpl* t)
	{
		m_bufferManager->bufferReleased(t);
	}

	RendererConfiguration* CRenderer::getRendererConfiguration()
	{
		return &m_rendererConfig;
	}

	void CRenderer::renderLoop()
	{
		YAPT_RENDERER_INTERNAL_WORK();
		YAPT_PROFILE_SET_THREAD_NAME("Render");
		while (true)
		{
			{
				std::unique_lock<std::mutex> lock(m_renderWorkerMutex);
				m_renderWorkerCondition.wait(lock, [this] {return m_renderWorkPending || m_shutDownRequested; });

				if (m_shutDownRequested)
				{
					//wait for the queue to be empty
					Gfx::waitForDeviceIdle(m_gfxHandle);
					return;
				}
			}

			executeFrame();

			{
				std::unique_lock<std::mutex> lock(m_renderWorkerMutex);
				m_renderWorkPending = false;
			}

			m_renderWorkerCondition.notify_one();
		}

	}

	void CRenderer::executeFrame()
	{
		YAPT_PROFILE_FUNCTION();

		m_perFrameAllocator.reset();
		m_jobSystem.reset(); //should force flush all jobs?

		JobHandle transformsAndBoundsJobs = m_renderObjectManager->issueTransformAndBoundsUpdateJobs(getJobSystem());
		JobHandle lightManagerJobs = m_lightManager->update(getJobSystem(), transformsAndBoundsJobs);

		//once for every pipeline, before any of them prepares
		m_sceneGpuData->update();

		if (m_renderPipelineMngr)
		{
			glm::ivec2 res = m_renderResolutionVar.getVec<ivec2p>();

			m_jobSystem.wait(transformsAndBoundsJobs);
			m_jobSystem.wait(lightManagerJobs);

			RenderPipeline::PrepareContext prepareContext;
			prepareContext.prepareTasksPool = &getJobSystem();
			prepareContext.renderWidth = res.x;
			prepareContext.renderHeight = res.y;

			m_readbackManager->onBeforeRender(m_renderPipelineMngr);
			m_renderPipelineMngr->setSwapChain(m_swapChain);

			JobHandle jobsToWait = m_renderPipelineMngr->prepare(prepareContext);
			getJobSystem().wait(jobsToWait);

			RenderPipeline::UpdateContext updateContext;
			updateContext.updateTasksPool = &getJobSystem();
			jobsToWait = m_renderPipelineMngr->update(updateContext);
			getJobSystem().wait(jobsToWait);

			m_sceneGpuData->updateAccelerationStructures();
		}
		else

		{
			m_jobSystem.wait(lightManagerJobs);
		}

		//only on a change: a failed timer setup logs once
		bool gpuTimersEnabled = m_gpuTimersVar.get() != 0;
		if (gpuTimersEnabled != m_gpuTimersEnabled)
		{
			Gfx::setGpuTimersEnabled(m_gfxHandle, gpuTimersEnabled);
			m_gpuTimersEnabled = gpuTimersEnabled;
		}

		Gfx::executeBegin(m_gfxHandle);
		m_gpuProfiler->update();
		if (m_renderPipelineMngr)
		{
			RenderPipeline::ExecuteContext execContext;
			execContext.executeTasksPool = &getJobSystem();
			//before the pipelines record, they read the TLAS handle while recording. The builds read the skinned vertices
			CommandBufferHandle sceneUpdates[2];
			size_t sceneUpdateCount = 0;
			for (CommandBufferHandle commands : { m_sceneGpuData->recordSkinning(), m_sceneGpuData->recordAccelerationStructureUpdates() })
			{
				if (commands != YAPT_NULL_HANDLE)
				{
					sceneUpdates[sceneUpdateCount++] = commands;
				}
			}
			m_renderPipelineMngr->execute(execContext, sceneUpdates, sceneUpdateCount);
			m_sceneGpuData->afterSubmit();
		}
		m_readbackManager->onAfterRender(m_renderPipelineMngr);
		Gfx::executeEnd(m_gfxHandle);

		++m_frameIndex;
	}


	void CRenderer::renderLoopEntry(CRenderer* CRenderer)
	{
		CRenderer->renderLoop();
	}

	void CRenderer::initVariables()
	{
		CRendererConfiguration& config = m_rendererConfig;
		const char* const offOn[] = { "OFF", "ON" };

		config.registerTexture(RVARNAME_SKYBOX);
		config.registerFloat(RVARNAME_ENV_INTENSITY_SCALE, 1.f, 0.f, 100000.f);
		m_renderResolutionVar = config.registerInt(RVARNAME_RENDER_RESOLUTION, ivec2p(1920, 1080), ivec2p(2, 2), ivec2p(99999999, 99999999));

		config.registerOptions(RVARNAME_ACCUMULATION_DISABLE, 0, offOn);
		//0 = unlimited
		config.registerInt(RVARNAME_ACCUMULATION_MAX_FRAMES, 0, 0, 99999999);

		config.registerOptions(RVARNAME_CULLING_FREEZE, 0, offOn);
		config.registerOptions(RVARNAME_CULLING_LOG_STATS, 0, offOn);
		config.registerInt(RVARNAME_CULLING_PYRAMID_MIP, 0, 0, DEPTH_PYRAMID_MAX_MIPS - 1);
		config.registerInt(RVARNAME_CULLING_MESHLET_ENTRY_BUDGET, 262144, 1024, 1 << 28);

		config.registerOptions(RVARNAME_TONEMAP_ENABLE, 1, offOn);
		config.registerFloat(RVARNAME_TONEMAP_TOE, 1.f, 0.f, 100.f);
		config.registerFloat(RVARNAME_TONEMAP_MID, 1.f, 0.f, 100.f);
		config.registerFloat(RVARNAME_TONEMAP_SHOULDER, 1.f, 0.f, 100.f);
		config.registerOptions(RVARNAME_TONEMAP_USE_AUTOEXPOSURE, 1, offOn);
		config.registerFloat(RVARNAME_TONEMAP_EXPOSURE_COMPENSATION, 0.f, -10000.f, 10000.f);
		config.registerFloat(RVARNAME_TONEMAP_EYE_ADAPT_SPEED, 1.f, 0.f, 1000.f);
		config.registerFloat(RVARNAME_TONEMAP_MANUALEXPOSURE, 1.f, 0.f, 9999999999999999.f);

		config.registerOptions(RVARNAME_SKINNING_LOG_STATS, 0, offOn);

		config.registerInt(RVARNAME_POSE_SLOTS_MAX_REFITS, 30, 0, 99999999);
		config.registerInt(RVARNAME_POSE_SLOTS_REBUILD_TRIANGLE_BUDGET, 200000, 0, 99999999);

		m_gpuTimersVar = config.registerOptions(RVARNAME_PROFILING_GPU_TIMERS, 0, offOn);

		//until the pipelines live in their own modules and register on load

		config.commitChanges();
	}

	GfxApiHandle CRenderer::getGfxHandle()
	{
		return m_gfxHandle;
	}

	CoreRenderResourcesUtility* CRenderer::getCoreResources()
	{
		return m_coreResourcesUtility;
	}

	ShaderLibrary* CRenderer::getShaderLibrary()
	{
		return m_shaderLibrary;
	}

	size_t CRenderer::getPipelineLength() const
	{
		return m_pipelineLength;
	}

	const RenderView& CRenderer::getCurrentRenderView() const
	{
		return *m_currentRenderView;
	}

	MeshManager& CRenderer::getMeshManager()
	{
		return *m_meshMngr;
	}

	MaterialManager& CRenderer::getMaterialManager()
	{
		return *m_materialMngr;
	}

	RenderObjectManager& CRenderer::getRenderObjectManager()
	{
		return *m_renderObjectManager;
	}

	PoseSlotManager& CRenderer::getPoseSlotManager()
	{
		return *m_poseSlotManager;
	}

	BindlessTextureManager* CRenderer::getTextureManager()
	{
		return m_textureManager;
	}

	BindlessBufferManager* CRenderer::getBufferManager()
	{
		return m_bufferManager;
	}

	LightManager* CRenderer::getLightManager()
	{
		return m_lightManager;
	}

	SceneGpuData* CRenderer::getSceneGpuData()
	{
		return m_sceneGpuData;
	}

	CRendererConfiguration& CRenderer::getConcreteRendererConfiguration()
	{
		return m_rendererConfig;
	}

	uint64_t CRenderer::getFrameIndex() const
	{
		return m_frameIndex;
	}

	uint64_t CRenderer::getViewVersion() const
	{
		return m_viewVersion;
	}

	RendererCache& CRenderer::getRendererCache()
	{
		return *m_rendererCache;
	}

	float CRenderer::getFrameDeltaInSeconds() const
	{
		return m_frameDeltaInSeconds;
	}
}
