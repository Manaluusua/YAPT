//Runs PrefixSumUtility on the GPU with every combination of its options and different value counts (up to a few million), reads the
//buffers back and compares them with sums calculated on the CPU. The whole buffers are compared, so writes outside of the sums fail too.
//
//    PrefixSumTest.exe                      both backends
//    PrefixSumTest.exe --backend Vulkan     only one (DirectX12 or Vulkan)
//
//Exit code 0 when every sum was right, 1 on wrong sums or a failed start, 3 on a failed assert

#include <Renderer/Renderer.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/Utility/PrefixSumUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <prefixSumTypes.h>

#include <windows.h>
#include <timeapi.h>
#include <crtdbg.h>
#include <csignal>
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <filesystem>
#include <thread>
#include <vector>

namespace YAPT
{
	namespace
	{
		const char* const PIPELINE_TYPE_NAME = "PrefixSumTest";
		const double READBACK_TIMEOUT_IN_SECONDS = 30.0;
		//untouched uints around the values and sums, every offset has to stay below this
		const uint32_t GUARD_UINTS = 64;
		const uint32_t COUNT_BUFFER_UINTS = 8;
		const uint32_t MAX_REPORTED_FAILURES = 20;

		//the block sums are scanned in groups of PREFIX_SUM_GROUP_SIZE blocks, this many values fill one group
		const uint32_t FULL_GROUP_OF_BLOCKS = PREFIX_SUM_GROUP_SIZE * PREFIX_SUM_BLOCK_SIZE;

		const uint32_t MAX_COUNTS[] = { 1000, PREFIX_SUM_BLOCK_SIZE, PREFIX_SUM_BLOCK_SIZE + 1, 100000, FULL_GROUP_OF_BLOCKS, 5000000 };

		//the ones that fit are run with each max count, in descending order so that the smaller ones see stale block sums
		const uint32_t COUNTS[] =
		{
			4999999, 3000001, 2 * FULL_GROUP_OF_BLOCKS + 1, 2 * FULL_GROUP_OF_BLOCKS, FULL_GROUP_OF_BLOCKS + 1, FULL_GROUP_OF_BLOCKS, FULL_GROUP_OF_BLOCKS - 1,
			65537, 12345, 2 * PREFIX_SUM_BLOCK_SIZE, PREFIX_SUM_BLOCK_SIZE + 1, PREFIX_SUM_BLOCK_SIZE, PREFIX_SUM_BLOCK_SIZE - 1,
			PREFIX_SUM_GROUP_SIZE + 1, PREFIX_SUM_GROUP_SIZE, PREFIX_SUM_VALUES_PER_THREAD + 1, PREFIX_SUM_VALUES_PER_THREAD, PREFIX_SUM_VALUES_PER_THREAD - 1, 1, 0
		};

		struct Offsets
		{
			uint32_t values; //in uints
			uint32_t sums;
			uint32_t count;
		};
		const Offsets OFFSETS[] = { { 0, 0, 0 }, { 1, 4, 3 }, { 64, 17, 7 }, { 5, 0, 1 } };

		enum Pattern
		{
			PATTERN_ONES,
			PATTERN_SMALL,
			PATTERN_FULL_RANGE, //the sums wrap around
			PATTERN_COUNT
		};
		const char* const PATTERN_NAMES[] = { "ones", "small", "full range" };

		enum TestBuffer
		{
			BUFFER_VALUES, //the sums too when in place
			BUFFER_SUMS,
			BUFFER_COUNT,
			BUFFER_TYPE_COUNT
		};
		const char* const BUFFER_NAMES[] = { "values", "sums", "count" };

		//shared by the main thread and the stage. The main thread only touches it while the render thread is idle, except for the readbacks
		//once the fence has signaled
		struct TestContext
		{
			PrefixSumDesc desc;

			//the current run
			uint32_t updateCount;
			Offsets offsets;
			std::vector<uint32_t> initial[BUFFER_TYPE_COUNT]; //empty when the options don't use the buffer

			BufferHandle readbacks[BUFFER_TYPE_COUNT];
			FenceHandle fence;
		};

		class PrefixSumTestStage final : public RenderStage
		{
		public:
			PrefixSumTestStage(TestContext* context)
				:m_context(context),
				m_buffers{}
			{

			}

			virtual void initialize(const InitializeData& data) override
			{
				m_context->fence = InvalidFenceHandle;
				m_prefixSum.initialize(getRenderer(), m_context->desc);
			}

			virtual void createNodes() override
			{
				m_prefixSum.createNodes(getGraph());
				getGraph()->markSlotUsedAfterGraph(getConnection(BUFFER_VALUES).node, getConnection(BUFFER_VALUES).slot);
				getGraph()->markSlotUsedAfterGraph(getConnection(BUFFER_SUMS).node, getConnection(BUFFER_SUMS).slot);
			}

			virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override
			{
				const char* const names[] = { "Prefix Sum Test Values", "Prefix Sum Test Sums", "Prefix Sum Test Count" };
				const char* const readbackNames[] = { "Prefix Sum Test Values Readback", "Prefix Sum Test Sums Readback", "Prefix Sum Test Count Readback" };
				for (size_t i = 0; i < BUFFER_TYPE_COUNT; ++i)
				{
					if (m_context->initial[i].empty())
					{
						m_buffers[i] = YAPT_NULL_HANDLE;
						m_context->readbacks[i] = YAPT_NULL_HANDLE;
						continue;
					}
					size_t size = m_context->initial[i].size() * sizeof(uint32_t);
					RenderStageConnection connection = getConnection((TestBuffer)i);
					RenderGraphResourceId id = connection.node->getRenderGraphResourceIdForSlot(connection.slot);
					ResourceUsage usage = getGraph()->getRenderGraphResourceDescription(id).resourceUsage | RESOURCE_USAGE_COPY_SOURCE | RESOURCE_USAGE_COPY_DESTINATION;
					m_buffers[i] = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(usage, size), names[i]);
					getGraph()->setRenderGraphResourceBuffer(id, m_buffers[i]);
					m_context->readbacks[i] = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, size, MemoryType::CPU_MAPPABLE_READBACK), readbackNames[i]);
				}
				m_prefixSum.onRenderGraphCompiled(data.renderGraphLifetimeResources);
			}

			virtual JobHandle prepare(const PrepareData& data) override { return {}; }

			virtual JobHandle update(const UpdateData& data) override
			{
				freeFence();
				for (size_t i = 0; i < BUFFER_TYPE_COUNT; ++i)
				{
					if (m_buffers[i] != YAPT_NULL_HANDLE)
					{
						const std::vector<uint32_t>& initial = m_context->initial[i];
						Gfx::uploadBuffer(getRenderer()->getGfxHandle(), m_buffers[i], 0, initial.size() * sizeof(uint32_t), initial.data(), GpuUploadStage::DURING_RENDER);
					}
				}
				const Offsets& offsets = m_context->offsets;
				m_prefixSum.update(m_context->updateCount, offsets.values * sizeof(uint32_t), offsets.sums * sizeof(uint32_t), offsets.count * sizeof(uint32_t));
				return {};
			}

			virtual void beforeExecute(const ExecuteData& data) override {}

			virtual void afterSubmit() override
			{
				BufferReadbackDefinition copies[BUFFER_TYPE_COUNT];
				uint32_t copyCount = 0;
				for (size_t i = 0; i < BUFFER_TYPE_COUNT; ++i)
				{
					if (m_buffers[i] != YAPT_NULL_HANDLE)
					{
						copies[copyCount++] = { m_buffers[i], m_context->readbacks[i], { 0, 0, m_context->initial[i].size() * sizeof(uint32_t) } };
					}
				}
				ReadbackDefinitions defs = {};
				defs.bufferReadbackDefinitions = copies;
				defs.bufferReadbackCount = copyCount;

				GfxApiHandle gfx = getRenderer()->getGfxHandle();
				m_context->fence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
				Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_context->fence);
			}

			virtual void shutdown() override
			{
				freeFence();
				m_prefixSum.shutdown();
			}

			virtual RenderStageConnection getOutputConnection(size_t id) override { return {}; }
			virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override {}

		private:

			RenderStageConnection getConnection(TestBuffer buffer) const
			{
				switch (buffer)
				{
				case BUFFER_VALUES:
					return m_prefixSum.getInput(PrefixSumUtility::CONNECTION_VALUES);
				case BUFFER_COUNT:
					return m_prefixSum.getInput(PrefixSumUtility::CONNECTION_COUNT);
				default:
					return m_prefixSum.getOutput(PrefixSumUtility::CONNECTION_SUMS);
				}
			}

			void freeFence()
			{
				if (m_context->fence != InvalidFenceHandle)
				{
					Gfx::freeFence(getRenderer()->getGfxHandle(), m_context->fence);
					m_context->fence = InvalidFenceHandle;
				}
			}

			TestContext* m_context;
			PrefixSumUtility m_prefixSum;
			BufferHandle m_buffers[BUFFER_TYPE_COUNT];
		};

		class PrefixSumTestPipeline final : public RenderPipelineBase
		{
		public:
			PrefixSumTestPipeline(TestContext* context)
				:m_context(context)
			{

			}

		protected:
			virtual void createStages() override { addRenderStage(new PrefixSumTestStage(m_context)); }
			virtual void connectStages() override {}

		private:
			TestContext* m_context;
		};

		RenderPipeline* createTestPipeline(void* userData)
		{
			return new PrefixSumTestPipeline(static_cast<TestContext*>(userData));
		}

		//xorshift32, the same numbers on every run
		class Random
		{
		public:
			uint32_t next()
			{
				m_state ^= m_state << 13;
				m_state ^= m_state >> 17;
				m_state ^= m_state << 5;
				return m_state;
			}

		private:
			uint32_t m_state = 0x9E3779B9u;
		};

		class PrefixSumTest
		{
		public:
			PrefixSumTest(Renderer* renderer)
				:m_renderer(renderer),
				m_gfx(static_cast<CRenderer*>(renderer)->getGfxHandle()),
				m_context{},
				m_runCount(0),
				m_failureCount(0),
				m_timedOut(false)
			{

			}

			bool run()
			{
				if (!m_renderer->registerRenderPipelineType(PIPELINE_TYPE_NAME, createTestPipeline, &m_context))
				{
					return false;
				}

				for (uint32_t maxCount : MAX_COUNTS)
				{
					uint32_t runsBefore = m_runCount;
					uint32_t failuresBefore = m_failureCount;
					createNoise(maxCount + 2 * GUARD_UINTS);
					for (uint32_t options = 0; options < 8 && !m_timedOut; ++options)
					{
						PrefixSumDesc desc = {};
						desc.name = "prefixSumTest";
						desc.maxCount = maxCount;
						desc.inclusive = (options & 1) != 0;
						desc.inPlace = (options & 2) != 0;
						desc.gpuCount = (options & 4) != 0;
						testOptions(desc);
					}
					printf("  up to %7u values: %u runs, %u failed\n", maxCount, m_runCount - runsBefore, m_failureCount - failuresBefore);
					fflush(stdout);
					if (m_timedOut)
					{
						return false;
					}
				}
				printf("  %u runs, %u failed\n", m_runCount, m_failureCount);
				return m_failureCount == 0;
			}

		private:

			void createNoise(size_t count)
			{
				Random random;
				for (std::vector<uint32_t>& noise : m_noise)
				{
					noise.resize(count);
					for (uint32_t& value : noise)
					{
						value = random.next();
					}
				}
			}

			void testOptions(const PrefixSumDesc& desc)
			{
				//the stage sizes its buffers by these
				m_context.desc = desc;
				m_context.initial[BUFFER_VALUES] = m_noise[BUFFER_VALUES];
				m_context.initial[BUFFER_SUMS] = desc.inPlace ? std::vector<uint32_t>() : m_noise[BUFFER_SUMS];
				m_context.initial[BUFFER_COUNT].assign(desc.gpuCount ? COUNT_BUFFER_UINTS : 0, ~0u);

				RCPtr<RenderPipeline> pipeline = m_renderer->createRenderPipeline(PIPELINE_TYPE_NAME);

				const uint32_t overMax = desc.maxCount + 1000;
				testCount(pipeline.get(), desc.maxCount, desc.maxCount);
				testCount(pipeline.get(), overMax, overMax);
				for (uint32_t count : COUNTS)
				{
					if (count >= desc.maxCount)
					{
						continue;
					}
					testCount(pipeline.get(), count, desc.gpuCount ? ~0u : count);
					if (desc.gpuCount)
					{
						testCount(pipeline.get(), desc.maxCount, count);
					}
				}

				//the stage points to m_context, so it has to be gone before the next options: one frame hands the pipeline over, it's shut
				//down pipeline length + 1 frames later and one more frame waits for that
				pipeline = nullptr;
				for (size_t i = 0; i < static_cast<CRenderer*>(m_renderer)->getPipelineLength() + 3; ++i)
				{
					renderFrame();
				}
			}

			//gpuCount is only used with the gpuCount option
			void testCount(RenderPipeline* pipeline, uint32_t updateCount, uint32_t gpuCount)
			{
				if (m_timedOut)
				{
					return;
				}
				//wait for the previous run's empty frames, the render thread doesn't read the context after that
				renderFrame();

				const PrefixSumDesc& desc = m_context.desc;
				Pattern pattern = (Pattern)(m_runCount % PATTERN_COUNT);
				Offsets offsets = OFFSETS[m_runCount % countOf(OFFSETS)];
				if (desc.inPlace)
				{
					offsets.sums = offsets.values;
				}
				++m_runCount;

				uint32_t count = glm::min(updateCount, desc.maxCount);
				if (desc.gpuCount)
				{
					count = glm::min(count, gpuCount);
				}

				m_context.updateCount = updateCount;
				m_context.offsets = offsets;
				//noise past the values and in the sums: summing too many values or leaving sums out shows up
				setValues(pattern, offsets.values, count);
				if (!desc.inPlace)
				{
					m_context.initial[BUFFER_SUMS] = m_noise[BUFFER_SUMS];
				}
				if (desc.gpuCount)
				{
					m_context.initial[BUFFER_COUNT].assign(COUNT_BUFFER_UINTS, count / 2 + 1);
					m_context.initial[BUFFER_COUNT][offsets.count] = gpuCount;
				}

				m_renderer->queueRenderPipeline(pipeline, {});
				renderFrame();
				if (!waitForReadback())
				{
					m_timedOut = true;
					reportFailure(pattern, updateCount, gpuCount, "the readback never finished");
					return;
				}

				calculateExpected(count);
				checkBuffers(pattern, updateCount, gpuCount);
			}

			void setValues(Pattern pattern, uint32_t offset, uint32_t count)
			{
				std::vector<uint32_t>& initial = m_context.initial[BUFFER_VALUES];
				initial = m_noise[BUFFER_VALUES];
				uint32_t* values = initial.data() + offset;
				if (pattern == PATTERN_FULL_RANGE)
				{
					return;
				}
				for (uint32_t i = 0; i < count; ++i)
				{
					values[i] = pattern == PATTERN_ONES ? 1u : values[i] & 0xFu;
				}
			}

			void calculateExpected(uint32_t count)
			{
				TestBuffer sumsBuffer = m_context.desc.inPlace ? BUFFER_VALUES : BUFFER_SUMS;
				m_expectedSums = m_context.initial[sumsBuffer];
				const uint32_t* values = m_context.initial[BUFFER_VALUES].data() + m_context.offsets.values;
				uint32_t* sums = m_expectedSums.data() + m_context.offsets.sums;
				uint32_t sum = 0;
				for (uint32_t i = 0; i < count; ++i)
				{
					uint32_t next = sum + values[i];
					sums[i] = m_context.desc.inclusive ? next : sum;
					sum = next;
				}
			}

			void checkBuffers(Pattern pattern, uint32_t updateCount, uint32_t gpuCount)
			{
				TestBuffer sumsBuffer = m_context.desc.inPlace ? BUFFER_VALUES : BUFFER_SUMS;
				bool failed = false;
				for (size_t i = 0; i < BUFFER_TYPE_COUNT && !failed; ++i)
				{
					//nothing else than the sums may change
					const std::vector<uint32_t>& expected = i == sumsBuffer ? m_expectedSums : m_context.initial[i];
					if (expected.empty())
					{
						continue;
					}
					size_t size = expected.size() * sizeof(uint32_t);
					const uint32_t* result = static_cast<const uint32_t*>(Gfx::map(m_gfx, m_context.readbacks[i], 0, size));
					if (memcmp(result, expected.data(), size) != 0)
					{
						failed = true;
						uint32_t wrongCount = 0;
						size_t firstWrong = 0;
						for (size_t k = 0; k < expected.size(); ++k)
						{
							if (result[k] != expected[k] && wrongCount++ == 0)
							{
								firstWrong = k;
							}
						}
						uint32_t offset = i == sumsBuffer ? m_context.offsets.sums : (i == BUFFER_VALUES ? m_context.offsets.values : m_context.offsets.count);
						char message[256];
						snprintf(message, sizeof(message), "%u wrong uints in the %s buffer, first at entry %lld: %u instead of %u",
							wrongCount, BUFFER_NAMES[i], (long long)firstWrong - offset, result[firstWrong], expected[firstWrong]);
						reportFailure(pattern, updateCount, gpuCount, message);
					}
					Gfx::unmap(m_gfx, m_context.readbacks[i], 0, 0);
				}
			}

			void reportFailure(Pattern pattern, uint32_t updateCount, uint32_t gpuCount, const char* message)
			{
				++m_failureCount;
				if (m_failureCount > MAX_REPORTED_FAILURES)
				{
					return;
				}
				const PrefixSumDesc& desc = m_context.desc;
				char gpuCountText[32] = "";
				if (desc.gpuCount)
				{
					snprintf(gpuCountText, sizeof(gpuCountText), ", GPU count %u", gpuCount);
				}
				printf("  FAILED: max count %u, %s, %s, count %u%s, %s values, offsets %u/%u/%u: %s\n", desc.maxCount, desc.inclusive ? "inclusive" : "exclusive",
					desc.inPlace ? "in place" : "separate sums", updateCount, gpuCountText, PATTERN_NAMES[pattern], m_context.offsets.values, m_context.offsets.sums, m_context.offsets.count, message);
				if (m_failureCount == MAX_REPORTED_FAILURES)
				{
					printf("  not listing any more failures\n");
				}
				fflush(stdout);
			}

			//waits for the previous frame before starting the new one
			void renderFrame()
			{
				RenderParameters params;
				params.view = mat4(1.f);
				params.projection = mat4(1.f);
				params.nearFar = vec2(0.1f, 100.f);
				params.frameDeltaInSeconds = 1.f / 60.f;
				m_renderer->render(params);
			}

			bool waitForReadback()
			{
				auto start = std::chrono::steady_clock::now();
				//the first empty frame waits until the fence has been issued
				renderFrame();
				while (Gfx::getFenceState(m_gfx, m_context.fence) != FenceState::Signaled)
				{
					if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > READBACK_TIMEOUT_IN_SECONDS)
					{
						return false;
					}
					std::this_thread::sleep_for(std::chrono::microseconds(100));
					renderFrame();
				}
				return true;
			}

			Renderer* m_renderer;
			GfxApiHandle m_gfx;
			TestContext m_context;
			std::vector<uint32_t> m_noise[2]; //BUFFER_VALUES and BUFFER_SUMS
			std::vector<uint32_t> m_expectedSums;
			uint32_t m_runCount;
			uint32_t m_failureCount;
			bool m_timedOut;
		};

		//nothing is presented, but the Vulkan backend picks its device and formats with a surface
		HWND createHiddenWindow()
		{
			return CreateWindowExA(0, "STATIC", "PrefixSumTest", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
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
				PrefixSumTest test(renderer);
				success = test.run();
				//before the test goes away, its pipelines point to it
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
		printf("usage: PrefixSumTest [--backend DirectX12|Vulkan]\n");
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
