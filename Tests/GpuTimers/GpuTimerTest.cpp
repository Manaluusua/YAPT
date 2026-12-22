//Checks the Gfx GPU timers: a render graph node writes nested timers (and one that is never ended) every frame, and reads back the
//timers of the completed frame on the render thread. The render graph wraps the node in a timer named after it. Timers are switched
//with the _DEBUG.Profiling.GpuTimers variable: off for the first frames, on for a while and off again at the end.
//
//    GpuTimerTest.exe                      both backends
//    GpuTimerTest.exe --backend Vulkan     only one (DirectX12 or Vulkan)
//
//Exit code 0 when every check passed, 1 on a failed check or start, 3 on a failed assert

#include <Renderer/Renderer.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/RendererConfiguration.h>
#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Gfx/RenderGraph/RenderGraph.h>

#include <windows.h>
#include <timeapi.h>
#include <crtdbg.h>
#include <csignal>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace YAPT
{
	namespace
	{
		const char* const PIPELINE_TYPE_NAME = "GpuTimerTest";
		const char* const NODE_NAME = "GpuTimerTest node";
		const char* const OUTER_NAME = "GpuTimerTest outer";
		const char* const UNENDED_NAME = "GpuTimerTest never ended";
		const uint32_t DISABLED_FRAMES_BEFORE = 5;
		const uint32_t ENABLED_FRAMES = 30;
		const uint32_t DISABLED_FRAMES_AFTER = 10;
		const uint32_t MAX_REPORTED_FAILURES = 20;
		//between a completed frame's timers and the calibration taken while reading them
		const double MAX_TIMER_AGE_IN_SECONDS = 5.0;
		const double MAX_CALIBRATION_AGE_IN_SECONDS = 1.0;

		struct FrameObservation
		{
			bool timerStarted;
			bool hadResults;
		};

		//written on the render thread, read by the main thread once the render thread is idle
		struct TestContext
		{
			std::mutex mutex;
			uint32_t recordedFrames = 0;
			uint64_t lastResultFrame = 0;
			bool hasLastResultFrame = false;
			//backend frame number minus the test's frame index in the inner timer's name, the same for every frame
			int64_t frameNumberOffset = 0;
			bool hasFrameNumberOffset = false;
			uint32_t calibrationChecks = 0;
			std::vector<FrameObservation> frames;
			std::vector<std::string> failures;

			void fail(const char* format, ...)
			{
				char message[512];
				va_list args;
				va_start(args, format);
				vsnprintf(message, sizeof(message), format, args);
				va_end(args);
				failures.push_back(message);
			}
		};

		double qpcSecondsBetween(uint64_t from, uint64_t to)
		{
			LARGE_INTEGER frequency;
			QueryPerformanceFrequency(&frequency);
			return (double)((int64_t)to - (int64_t)from) / (double)frequency.QuadPart;
		}

		void checkCompletedTimers(GfxApiHandle gfx, TestContext& context, FrameObservation& observation)
		{
			GpuTimerFrameResults results = {};
			observation.hadResults = Gfx::getCompletedGpuTimers(gfx, results);
			if (!observation.hadResults)
			{
				return;
			}

			if (context.hasLastResultFrame && results.frameNumber <= context.lastResultFrame)
			{
				context.fail("frame number %llu after %llu", results.frameNumber, context.lastResultFrame);
			}
			context.lastResultFrame = results.frameNumber;
			context.hasLastResultFrame = true;

			if (results.nanosecondsPerTick <= 0.0)
			{
				context.fail("%f nanoseconds per tick", results.nanosecondsPerTick);
			}

			//the renderer's present pipeline adds timers for its own nodes
			const GpuTimerResult* node = nullptr;
			const GpuTimerResult* outer = nullptr;
			const GpuTimerResult* inner = nullptr;
			for (size_t i = 0; i < results.timerCount; ++i)
			{
				const GpuTimerResult& timer = results.timers[i];
				if (timer.name == nullptr || timer.name[0] == '\0')
				{
					context.fail("frame %llu has a timer without a name", results.frameNumber);
					continue;
				}
				if (strcmp(timer.name, NODE_NAME) == 0)
				{
					if (node != nullptr)
					{
						context.fail("frame %llu has the node timer twice", results.frameNumber);
					}
					node = &timer;
				}
				else if (strcmp(timer.name, OUTER_NAME) == 0)
				{
					outer = &timer;
				}
				else if (strncmp(timer.name, "GpuTimerTest inner ", 19) == 0)
				{
					inner = &timer;
					unsigned int frameIndex = 0;
					if (sscanf(timer.name + 19, "%u", &frameIndex) != 1)
					{
						context.fail("frame %llu has the inner timer \"%s\"", results.frameNumber, timer.name);
						continue;
					}
					int64_t offset = (int64_t)results.frameNumber - (int64_t)frameIndex;
					if (context.hasFrameNumberOffset && offset != context.frameNumberOffset)
					{
						context.fail("frame %llu has the inner timer \"%s\", it is from another frame", results.frameNumber, timer.name);
					}
					context.frameNumberOffset = offset;
					context.hasFrameNumberOffset = true;
				}
				else if (strcmp(timer.name, UNENDED_NAME) == 0)
				{
					context.fail("frame %llu has the timer that was never ended", results.frameNumber);
				}
				else if (strncmp(timer.name, "GpuTimerTest", 12) == 0)
				{
					context.fail("frame %llu has an unknown timer \"%s\"", results.frameNumber, timer.name);
				}
				if (timer.endTicks < timer.beginTicks)
				{
					context.fail("timer \"%s\" ends before it begins (%llu < %llu)", timer.name, timer.endTicks, timer.beginTicks);
				}
			}

			if (node == nullptr || outer == nullptr || inner == nullptr)
			{
				context.fail("frame %llu has %zu timers, the node%s, outer%s or inner%s timer is missing", results.frameNumber, results.timerCount,
					node ? "" : " (missing)", outer ? "" : " (missing)", inner ? "" : " (missing)");
				return;
			}
			if (inner->beginTicks < outer->beginTicks || inner->endTicks > outer->endTicks)
			{
				context.fail("frame %llu: inner [%llu, %llu] is not inside outer [%llu, %llu]", results.frameNumber, inner->beginTicks, inner->endTicks, outer->beginTicks, outer->endTicks);
			}
			if (outer->beginTicks < node->beginTicks || outer->endTicks > node->endTicks)
			{
				context.fail("frame %llu: outer [%llu, %llu] is not inside the node [%llu, %llu]", results.frameNumber, outer->beginTicks, outer->endTicks, node->beginTicks, node->endTicks);
			}

			GpuClockCalibration calibration = {};
			if (!Gfx::getGpuClockCalibration(gfx, calibration))
			{
				context.fail("no GPU clock calibration");
				return;
			}
			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			double calibrationAge = qpcSecondsBetween(calibration.cpuQpcTicks, (uint64_t)now.QuadPart);
			if (calibrationAge < 0.0 || calibrationAge > MAX_CALIBRATION_AGE_IN_SECONDS)
			{
				context.fail("the calibration's QPC value is %f s from now", calibrationAge);
			}
			//the frame completed before the calibration was taken, on the same clock
			double timerAge = ((double)calibration.gpuTicks - (double)outer->endTicks) * calibration.nanosecondsPerTick * 1e-9;
			if (timerAge < 0.0 || timerAge > MAX_TIMER_AGE_IN_SECONDS)
			{
				context.fail("frame %llu ended %f s before the calibration", results.frameNumber, timerAge);
			}
			++context.calibrationChecks;
		}

		void recordTimers(RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
		{
			TestContext& context = *static_cast<TestContext*>(usrData);
			GfxApiHandle gfx = node->getGraph()->getGfxApiHandle();
			CommandBufferHandle cmd = execContext.cmdBuffer;

			std::lock_guard<std::mutex> lock(context.mutex);
			FrameObservation observation = {};
			checkCompletedTimers(gfx, context, observation);

			//the inner name is built on the stack, the timer has to keep a copy
			char innerName[64];
			snprintf(innerName, sizeof(innerName), "GpuTimerTest inner %u", context.recordedFrames);

			GpuTimerId outer = Gfx::beginGpuTimer(gfx, cmd, OUTER_NAME);
			GpuTimerId inner = Gfx::beginGpuTimer(gfx, cmd, innerName);
			memset(innerName, 0, sizeof(innerName));
			Gfx::endGpuTimer(gfx, cmd, inner);
			Gfx::beginGpuTimer(gfx, cmd, UNENDED_NAME);
			Gfx::endGpuTimer(gfx, cmd, outer);

			observation.timerStarted = outer != INVALID_GPU_TIMER;
			if ((outer != INVALID_GPU_TIMER) != (inner != INVALID_GPU_TIMER))
			{
				context.fail("only one of the timers began");
			}
			context.frames.push_back(observation);
			++context.recordedFrames;
		}

		class GpuTimerTestStage final : public RenderStage
		{
		public:
			GpuTimerTestStage(TestContext* context)
				:m_context(context)
			{

			}

			virtual void initialize(const InitializeData& data) override {}
			virtual void createNodes() override
			{
				getGraph()->createComputeNode(0, nullptr, recordTimers, m_context, NODE_NAME);
			}
			virtual JobHandle prepare(const PrepareData& data) override { return {}; }
			virtual JobHandle update(const UpdateData& data) override { return {}; }
			virtual void beforeExecute(const ExecuteData& data) override {}
			virtual void shutdown() override {}
			virtual RenderStageConnection getOutputConnection(size_t id) override { return {}; }
			virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override {}

		private:
			TestContext* m_context;
		};

		class GpuTimerTestPipeline final : public RenderPipelineBase
		{
		public:
			GpuTimerTestPipeline(TestContext* context)
				:m_context(context)
			{

			}

		protected:
			virtual void createStages() override { addRenderStage(new GpuTimerTestStage(m_context)); }
			virtual void connectStages() override {}

		private:
			TestContext* m_context;
		};

		RenderPipeline* createTestPipeline(void* userData)
		{
			return new GpuTimerTestPipeline(static_cast<TestContext*>(userData));
		}

		void renderFrame(Renderer* renderer)
		{
			RenderParameters params;
			params.view = mat4(1.f);
			params.projection = mat4(1.f);
			params.nearFar = vec2(0.1f, 100.f);
			params.frameDeltaInSeconds = 1.f / 60.f;
			renderer->render(params);
		}

		bool areTimersEnabled(uint32_t frame)
		{
			return frame >= DISABLED_FRAMES_BEFORE && frame < DISABLED_FRAMES_BEFORE + ENABLED_FRAMES;
		}

		bool runTest(Renderer* renderer, TestContext& context)
		{
			if (!renderer->registerRenderPipelineType(PIPELINE_TYPE_NAME, createTestPipeline, &context))
			{
				printf("  failed to register the pipeline\n");
				return false;
			}

			RendererVariable* variable = renderer->getRendererConfiguration()->getRendererVariable(RVARNAME_PROFILING_GPU_TIMERS);
			if (variable == nullptr || variable->getType() != RendererVariableType::OPTIONS)
			{
				printf("  no options variable %s\n", RVARNAME_PROFILING_GPU_TIMERS);
				return false;
			}
			RenderVariableOptions* timersVariable = static_cast<RenderVariableOptions*>(variable);

			RCPtr<RenderPipeline> pipeline = renderer->createRenderPipeline(PIPELINE_TYPE_NAME);
			const uint32_t frameCount = DISABLED_FRAMES_BEFORE + ENABLED_FRAMES + DISABLED_FRAMES_AFTER;
			for (uint32_t i = 0; i < frameCount; ++i)
			{
				//applied by the next render call, before the frame records
				timersVariable->set(areTimersEnabled(i) ? 1 : 0);
				renderer->queueRenderPipeline(pipeline.get(), {});
				renderFrame(renderer);
			}
			pipeline = nullptr;
			size_t pipelineLength = static_cast<CRenderer*>(renderer)->getPipelineLength();
			for (size_t i = 0; i < pipelineLength + 3; ++i)
			{
				renderFrame(renderer);
			}

			std::lock_guard<std::mutex> lock(context.mutex);
			if (context.frames.size() != frameCount)
			{
				context.fail("the node ran %zu times, expected %u", context.frames.size(), frameCount);
			}
			else
			{
				uint32_t framesWithResults = 0;
				for (uint32_t i = 0; i < frameCount; ++i)
				{
					const FrameObservation& frame = context.frames[i];
					bool enabled = areTimersEnabled(i);
					if (frame.timerStarted != enabled)
					{
						context.fail("frame %u: timers %s but a timer %s", i, enabled ? "enabled" : "disabled", frame.timerStarted ? "began" : "did not begin");
					}
					//the first frames and the ones a frame pipeline after the timers were turned off have nothing to read
					bool resultsExpected = i >= DISABLED_FRAMES_BEFORE + pipelineLength && i < DISABLED_FRAMES_BEFORE + ENABLED_FRAMES;
					bool resultsImpossible = i <= DISABLED_FRAMES_BEFORE || i > DISABLED_FRAMES_BEFORE + ENABLED_FRAMES + pipelineLength;
					if (resultsExpected && !frame.hadResults)
					{
						context.fail("frame %u had no completed timers", i);
					}
					if (resultsImpossible && frame.hadResults)
					{
						context.fail("frame %u had completed timers while they were off", i);
					}
					framesWithResults += frame.hadResults ? 1 : 0;
				}
				printf("  %u frames, %u with completed timers, %u calibration checks\n", frameCount, framesWithResults, context.calibrationChecks);
			}

			for (size_t i = 0; i < context.failures.size() && i < MAX_REPORTED_FAILURES; ++i)
			{
				printf("  FAILED: %s\n", context.failures[i].c_str());
			}
			if (context.failures.size() > MAX_REPORTED_FAILURES)
			{
				printf("  and %zu more failures\n", context.failures.size() - MAX_REPORTED_FAILURES);
			}
			fflush(stdout);
			return context.failures.empty();
		}

		//nothing is presented, but the Vulkan backend picks its device and formats with a surface
		HWND createHiddenWindow()
		{
			return CreateWindowExA(0, "STATIC", "GpuTimerTest", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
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
			TestContext context;
			if (renderer->initialize(config))
			{
				success = runTest(renderer, context);
			}
			else
			{
				printf("  failed to initialize the renderer\n");
			}
			destroyRenderer(renderer);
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
		printf("usage: GpuTimerTest [--backend DirectX12|Vulkan]\n");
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
