//Uploads into different buffers while a compute load keeps the GPU several frames behind, then reads the buffers back. Upload memory
//that is used again before its copies have finished shows up as a buffer with the data of a later upload.
//
//    UploadTest.exe                      both backends
//    UploadTest.exe --backend Vulkan     only one (DirectX12 or Vulkan)
//
//Exit code 0 when every buffer had its own data, 1 on wrong data or a failed start, 3 on a failed assert

#include <Renderer/Renderer.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Common/Vector.h>

#include <windows.h>
#include <timeapi.h>
#include <crtdbg.h>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <stdio.h>
#include <string.h>
#include <thread>

namespace YAPT
{
	namespace
	{
		const char* const PIPELINE_TYPE_NAME = "UploadTest";
		const char* const SHADER_ROOT = "shaders/UploadTest";
		const double READBACK_TIMEOUT_IN_SECONDS = 30.0;

		const size_t UPLOAD_COUNT = 12;
		//a few of these have to fit into the upload memory of one frame, larger uploads get buffers of their own
		const size_t UPLOAD_SIZE = 16 * 1024 * 1024;
		const size_t UINTS_PER_UPLOAD = UPLOAD_SIZE / sizeof(uint32_t);

		const uint32_t LOAD_THREADS = 1024 * 1024;
		const uint32_t LOAD_GROUP_SIZE = 64; //load.comp
		const double LOAD_IN_MS = 30.0;
		//the uploads are never overtaken when the GPU is faster than this
		const double MIN_LOAD_IN_MS = 15.0;

		enum class UploadTime
		{
			BEFORE_RENDER,
			DURING_RENDER,
			AFTER_RENDER_CALL //BEFORE_RENDER uploads of the next frame, between render() and prepare()
		};

		struct TestCase
		{
			const char* name;
			UploadTime time;
			size_t frameInterval;
		};
		const TestCase TEST_CASES[] =
		{
			{ "before render, every frame", UploadTime::BEFORE_RENDER, 1 },
			{ "before render, every 2nd frame", UploadTime::BEFORE_RENDER, 2 },
			{ "before render, every 3rd frame", UploadTime::BEFORE_RENDER, 3 },
			{ "during render, every frame", UploadTime::DURING_RENDER, 1 },
			{ "during render, every 3rd frame", UploadTime::DURING_RENDER, 3 },
			{ "between render() and prepare(), every frame", UploadTime::AFTER_RENDER_CALL, 1 },
			{ "between render() and prepare(), every 3rd frame", UploadTime::AFTER_RENDER_CALL, 3 }
		};

		//shared by the main thread and the stage. The main thread only changes it while the render thread is idle
		struct TestContext
		{
			uint32_t loadIterations;
			size_t duringRenderInterval; //0 without uploads from the render thread
			size_t duringRenderFrame;
			bool readBack;

			Vector<uint32_t> data[UPLOAD_COUNT];
			BufferHandle buffers[UPLOAD_COUNT];
			BufferHandle readbacks[UPLOAD_COUNT];
			FenceHandle fence;
		};

		class UploadTestStage final : public RenderStage
		{
		public:
			UploadTestStage(TestContext* context)
				:m_context(context),
				m_node(nullptr),
				m_output(YAPT_NULL_HANDLE),
				m_isBound(false)
			{

			}

			virtual void initialize(const InitializeData& data) override
			{
				CRenderer* renderer = getRenderer();
				m_loadPass.init(renderer, renderer->getShaderLibrary()->getShaderPipeline("uploadTestLoad"), nullptr, 0, nullptr, 0);
				m_loadPass.createPipelineState();
			}

			virtual void createNodes() override
			{
				const RenderGraphNodeSlotDefinition slots[] = { RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE) };
				m_node = getGraph()->createComputeNode(countOf(slots), slots, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
					{
						UploadTestStage* stage = static_cast<UploadTestStage*>(usrData);
						stage->m_loadPass.bindForDispatch(execContext.cmdBuffer);
						stage->m_loadPass.pushConstants(execContext.cmdBuffer, &stage->m_context->loadIterations, sizeof(uint32_t));
						Gfx::dispatch(stage->getRenderer()->getGfxHandle(), execContext.cmdBuffer, LOAD_THREADS / LOAD_GROUP_SIZE, 1, 1);
					}, this, "uploadTestLoad");
				getGraph()->markSlotUsedAfterGraph(m_node, 0);
			}

			virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override
			{
				RenderGraphResourceId id = m_node->getRenderGraphResourceIdForSlot(0);
				ResourceUsage usage = getGraph()->getRenderGraphResourceDescription(id).resourceUsage;
				m_output = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(usage, LOAD_THREADS * sizeof(uint32_t)), "Upload Test Load Output");
				getGraph()->setRenderGraphResourceBuffer(id, m_output);
			}

			virtual JobHandle prepare(const PrepareData& data) override { return {}; }

			virtual JobHandle update(const UpdateData& data) override
			{
				GfxApiHandle gfx = getRenderer()->getGfxHandle();
				if (m_context->duringRenderInterval > 0)
				{
					const size_t frame = m_context->duringRenderFrame++;
					const size_t index = frame / m_context->duringRenderInterval;
					if (frame % m_context->duringRenderInterval == 0 && index < UPLOAD_COUNT)
					{
						Gfx::uploadBuffer(gfx, m_context->buffers[index], 0, UPLOAD_SIZE, m_context->data[index].data(), GpuUploadStage::DURING_RENDER);
					}
				}
				if (!m_isBound)
				{
					BufferViewDesc rawDesc;
					rawDesc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
					BufferViewHandle outputView = Gfx::getBufferView(gfx, m_output, rawDesc);
					DescriptorSetUpdate updates[] = { {0, 0, 1, DescriptorPtr(&outputView)} };
					m_loadPass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
					m_isBound = true;
				}
				return {};
			}

			virtual void beforeExecute(const ExecuteData& data) override {}

			virtual void afterSubmit() override
			{
				if (!m_context->readBack)
				{
					return;
				}
				BufferReadbackDefinition copies[UPLOAD_COUNT];
				for (size_t i = 0; i < UPLOAD_COUNT; ++i)
				{
					copies[i] = { m_context->buffers[i], m_context->readbacks[i], { 0, 0, UPLOAD_SIZE } };
				}
				ReadbackDefinitions defs = {};
				defs.bufferReadbackDefinitions = copies;
				defs.bufferReadbackCount = UPLOAD_COUNT;

				GfxApiHandle gfx = getRenderer()->getGfxHandle();
				m_context->fence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
				Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_context->fence);
			}

			virtual void shutdown() override { m_loadPass.deinit(); }

			virtual RenderStageConnection getOutputConnection(size_t id) override { return {}; }
			virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override {}

		private:
			TestContext* m_context;
			ComputeNode* m_node;
			PostProcessComputePassUtility m_loadPass;
			BufferHandle m_output;
			bool m_isBound;
		};

		class UploadTestPipeline final : public RenderPipelineBase
		{
		public:
			UploadTestPipeline(TestContext* context)
				:m_context(context)
			{

			}

		protected:
			virtual void createStages() override { addRenderStage(new UploadTestStage(m_context)); }
			virtual void connectStages() override {}

		private:
			TestContext* m_context;
		};

		RenderPipeline* createTestPipeline(void* userData)
		{
			return new UploadTestPipeline(static_cast<TestContext*>(userData));
		}

		class UploadTest
		{
		public:
			UploadTest(Renderer* renderer)
				:m_renderer(renderer),
				m_gfx(static_cast<CRenderer*>(renderer)->getGfxHandle()),
				m_context{},
				m_timedOut(false)
			{

			}

			bool run()
			{
				CRenderer* renderer = static_cast<CRenderer*>(m_renderer);
				if (!renderer->getShaderLibrary()->loadPipelineDefinitions("uploadTestPipelineDefinitions.json", SHADER_ROOT) ||
					!m_renderer->registerRenderPipelineType(PIPELINE_TYPE_NAME, createTestPipeline, &m_context))
				{
					printf("  failed to load the pipeline\n");
					return false;
				}
				createBuffers();
				m_pipeline = m_renderer->createRenderPipeline(PIPELINE_TYPE_NAME);

				const bool isLoadReady = calibrateLoad();
				bool success = isLoadReady;
				for (ptrdiff_t i = 0; i < countOf(TEST_CASES) && isLoadReady && !m_timedOut; ++i)
				{
					//a different top byte for each case, so data left from the one before is wrong too
					success = testCase(TEST_CASES[i], uint32_t(i + 1) << 24) && success;
				}

				m_pipeline = nullptr;
				for (size_t i = 0; i < renderer->getPipelineLength() + 3; ++i)
				{
					renderFrame();
				}
				destroyBuffers();
				return success;
			}

		private:

			void createBuffers()
			{
				const BufferDesc desc(RESOURCE_USAGE_STORAGE_BUFFER | RESOURCE_USAGE_COPY_SOURCE | RESOURCE_USAGE_COPY_DESTINATION, UPLOAD_SIZE);
				const BufferDesc readbackDesc(RESOURCE_USAGE_COPY_DESTINATION, UPLOAD_SIZE, MemoryType::CPU_MAPPABLE_READBACK);
				for (size_t i = 0; i < UPLOAD_COUNT; ++i)
				{
					m_context.buffers[i] = Gfx::createBuffer(m_gfx, desc, ResourceStateDescription::defaultInitialResourceState(), "Upload Test Buffer");
					m_context.readbacks[i] = Gfx::createBuffer(m_gfx, readbackDesc, ResourceStateDescription::defaultInitialResourceState(), "Upload Test Readback");
				}
				m_renderer->prepare();
			}

			void destroyBuffers()
			{
				for (size_t i = 0; i < UPLOAD_COUNT; ++i)
				{
					Gfx::destroyBuffer(m_gfx, m_context.buffers[i]);
					Gfx::destroyBuffer(m_gfx, m_context.readbacks[i]);
				}
			}

			bool calibrateLoad()
			{
				uint32_t iterations = 20000;
				double frameTime = 0.0;
				for (int i = 0; i < 4; ++i)
				{
					waitForRenderThread();
					m_context.loadIterations = iterations;
					frameTime = measureFrameTime();
					if (frameTime >= MIN_LOAD_IN_MS && frameTime <= 2.0 * LOAD_IN_MS)
					{
						break;
					}
					iterations = uint32_t(glm::clamp(iterations * LOAD_IN_MS / glm::max(frameTime, 0.1), 1.0, 1e8));
				}
				printf("  GPU load: %.1f ms per frame\n", frameTime);
				if (frameTime < MIN_LOAD_IN_MS)
				{
					printf("  FAILED: the load has to take at least %.1f ms\n", MIN_LOAD_IN_MS);
					return false;
				}
				return true;
			}

			double measureFrameTime()
			{
				const int FRAMES = 10;
				renderFrames(FRAMES);
				auto start = std::chrono::steady_clock::now();
				renderFrames(FRAMES);
				return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / FRAMES;
			}

			bool testCase(const TestCase& test, uint32_t firstValue)
			{
				for (size_t i = 0; i < UPLOAD_COUNT; ++i)
				{
					m_context.data[i].assign(UINTS_PER_UPLOAD, firstValue + uint32_t(i));
				}
				//fills the pipeline, so that the GPU is behind from the first upload on
				renderFrames(6);
				if (test.time == UploadTime::DURING_RENDER)
				{
					waitForRenderThread();
					m_context.duringRenderFrame = 0;
					m_context.duringRenderInterval = test.frameInterval;
				}

				for (size_t frame = 0; frame < UPLOAD_COUNT * test.frameInterval; ++frame)
				{
					const bool hasUpload = frame % test.frameInterval == 0;
					const size_t index = frame / test.frameInterval;
					if (hasUpload && test.time == UploadTime::BEFORE_RENDER)
					{
						upload(index);
					}
					render();
					if (hasUpload && test.time == UploadTime::AFTER_RENDER_CALL)
					{
						upload(index);
					}
					m_renderer->prepare();
				}

				//the last uploads are copied in one of these
				renderFrames(6);
				waitForRenderThread();
				m_context.duringRenderInterval = 0;
				m_context.readBack = true;
				renderFrame();
				waitForRenderThread();
				m_context.readBack = false;
				if (!waitForReadback())
				{
					m_timedOut = true;
					printf("  %-48s FAILED, the readback never finished\n", test.name);
					return false;
				}
				return checkBuffers(test, firstValue);
			}

			void upload(size_t index)
			{
				Gfx::uploadBuffer(m_gfx, m_context.buffers[index], 0, UPLOAD_SIZE, m_context.data[index].data(), GpuUploadStage::BEFORE_RENDER);
			}

			bool checkBuffers(const TestCase& test, uint32_t firstValue)
			{
				size_t wrongUints[UPLOAD_COUNT] = {};
				uint32_t wrongValues[UPLOAD_COUNT] = {};
				size_t wrongBufferCount = 0;
				for (size_t i = 0; i < UPLOAD_COUNT; ++i)
				{
					const uint32_t* result = static_cast<const uint32_t*>(Gfx::map(m_gfx, m_context.readbacks[i], 0, UPLOAD_SIZE));
					for (size_t k = 0; k < UINTS_PER_UPLOAD; ++k)
					{
						if (result[k] != firstValue + uint32_t(i) && wrongUints[i]++ == 0)
						{
							wrongValues[i] = result[k];
						}
					}
					Gfx::unmap(m_gfx, m_context.readbacks[i], 0, 0);
					wrongBufferCount += wrongUints[i] > 0;
				}

				printf("  %-48s %s, %zu of %zu buffers wrong\n", test.name, wrongBufferCount > 0 ? "FAILED" : "ok", wrongBufferCount, UPLOAD_COUNT);
				for (size_t i = 0; i < UPLOAD_COUNT; ++i)
				{
					if (wrongUints[i] == 0)
					{
						continue;
					}
					const double percentage = 100.0 * wrongUints[i] / UINTS_PER_UPLOAD;
					const uint32_t otherUpload = wrongValues[i] - firstValue;
					if (otherUpload < UPLOAD_COUNT)
					{
						printf("    upload %zu: %.1f%% wrong, has the data of upload %u\n", i, percentage, otherUpload);
					}
					else
					{
						printf("    upload %zu: %.1f%% wrong, first wrong value 0x%08x\n", i, percentage, wrongValues[i]);
					}
				}
				fflush(stdout);
				return wrongBufferCount == 0;
			}

			bool waitForReadback()
			{
				auto start = std::chrono::steady_clock::now();
				while (Gfx::getFenceState(m_gfx, m_context.fence) != FenceState::Signaled)
				{
					if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > READBACK_TIMEOUT_IN_SECONDS)
					{
						return false;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
				Gfx::freeFence(m_gfx, m_context.fence);
				return true;
			}

			void waitForRenderThread()
			{
				//every registration waits for it, also when the variable exists already
				const int32_t value = 0;
				m_renderer->registerIntVariable("UploadTest.Sync", 1, &value, nullptr, nullptr);
			}

			void render()
			{
				RenderParameters params;
				params.view = mat4(1.f);
				params.projection = mat4(1.f);
				params.nearFar = vec2(0.1f, 100.f);
				params.frameDeltaInSeconds = 1.f / 60.f;
				if (m_pipeline.get() != nullptr)
				{
					m_renderer->queueRenderPipeline(m_pipeline.get(), {});
				}
				m_renderer->render(params);
			}

			//in the order of the app, which prepares the next frame right after render()
			void renderFrame()
			{
				render();
				m_renderer->prepare();
			}

			void renderFrames(int count)
			{
				for (int i = 0; i < count; ++i)
				{
					renderFrame();
				}
			}

			Renderer* m_renderer;
			GfxApiHandle m_gfx;
			TestContext m_context;
			RCPtr<RenderPipeline> m_pipeline;
			bool m_timedOut;
		};

		//nothing is presented, but the Vulkan backend picks its device and formats with a surface
		HWND createHiddenWindow()
		{
			return CreateWindowExA(0, "STATIC", "UploadTest", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
		}

		bool testBackend(GraphicsBackend backend, const char* name)
		{
			printf("%s\n", name);
			fflush(stdout);
			HWND window = createHiddenWindow();

			RendererInitializeConfig config;
			config.renderSurfaceHandle = window;
			config.enableGPUDebugCapture = false;
			config.graphicsBackend = backend;

			bool success = false;
			Renderer* renderer = createRenderer();
			if (renderer->initialize(config))
			{
				UploadTest test(renderer);
				success = test.run();
				//before the test goes away, its pipeline points to it
				destroyRenderer(renderer);
			}
			else
			{
				printf("  failed to initialize the renderer\n");
				destroyRenderer(renderer);
			}
			DestroyWindow(window);
			printf("%s: %s\n", name, success ? "PASSED" : "FAILED");
			fflush(stdout);
			return success;
		}

		//a normal exit from the render thread deadlocks, see PyDebug.cpp
		void onAbort(int)
		{
			TerminateProcess(GetCurrentProcess(), 3);
		}

		void failFastOnAssert()
		{
			_set_error_mode(_OUT_TO_STDERR);
			_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
			signal(SIGABRT, onAbort);
			for (int reportType : { _CRT_ERROR, _CRT_ASSERT })
			{
				_CrtSetReportMode(reportType, _CRTDBG_MODE_FILE);
				_CrtSetReportFile(reportType, _CRTDBG_FILE_STDERR);
			}
		}
	}
}

int main(int argc, char** argv)
{
	using namespace YAPT;

	struct Backend
	{
		GraphicsBackend backend;
		const char* name;
	};
	const Backend backends[] = { { GraphicsBackend::DirectX12, "DirectX12" }, { GraphicsBackend::Vulkan, "Vulkan" } };

	const char* selected = nullptr;
	if (argc == 3 && strcmp(argv[1], "--backend") == 0)
	{
		selected = argv[2];
	}
	if ((argc != 1 && selected == nullptr) || (selected != nullptr && strcmp(selected, backends[0].name) != 0 && strcmp(selected, backends[1].name) != 0))
	{
		printf("usage: UploadTest [--backend DirectX12|Vulkan]\n");
		return 1;
	}

	failFastOnAssert();
	//the backends wait in short sleeps, which take 15 ms each with the default timer period
	timeBeginPeriod(1);

	//the renderer finds its shaders relative to the working directory, they are in the folder above the executable's
	wchar_t executablePath[MAX_PATH];
	GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
	std::filesystem::current_path(std::filesystem::path(executablePath).parent_path().parent_path());

	bool success = true;
	for (const Backend& backend : backends)
	{
		if (selected == nullptr || strcmp(selected, backend.name) == 0)
		{
			success = testBackend(backend.backend, backend.name) && success;
		}
	}
	return success ? 0 : 1;
}
