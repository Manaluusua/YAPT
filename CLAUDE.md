# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Git

Only read-only git commands (`status`, `diff`, `log`, `show`, `branch --list`, ...) are allowed unless the user explicitly says otherwise. In particular:

- Never create branches, git worktrees or other workspaces (including starting sessions in their own worktree) without asking first and getting an explicit yes.
- Never commit, amend, merge, rebase, reset, stash, push or delete branches without the user's explicit permission. Leave changes uncommitted in the working tree for the user to review and commit.

## Project overview

YAPT ("Yet Another Path Tracer") is a C++17 real-time/offline GPU path tracer with a bidirectional path tracing (BDPT) integrator, supporting both DirectX 12 and Vulkan backends behind a common abstraction layer. The C++ core is driven and inspected through a Python/Qt front-end via pybind11 bindings — `main.cpp` itself does almost nothing except boot an embedded Python interpreter and hand off to a bootstrap script.

## Build

Windows + MSVC only (the CMake build hard-errors with `message(FATAL_ERROR "not implemented")` for non-MSVC compilers).

```
cmake -S . -B Build -G "Visual Studio 17 2022"
cmake --build Build --config Debug
```

- vcpkg is auto-bootstrapped via `FetchContent` if not already on `PATH`; it provides Vulkan/Ktx/etc. dependencies. First configure can take a while.
- Both graphics backends are built, as `GfxDx12.dll` and `GfxVk.dll` (`-DYAPT_GFX_BUILD_DX12=OFF` / `-DYAPT_GFX_BUILD_VULKAN=OFF` skip one). `RENDERER_DX12`/`RENDERER_VK` are defined only inside the matching backend target. The backend is picked at startup, not at configure time: `[render] backend` in `settings.cfg` (`DirectX12` by default), overridden by the `YAPT_GRAPHICS_BACKEND` environment variable.
- `Source/Python/CMakeLists.txt` requires Python3 + pip and will `pip install` `pybind11`, `pyside6`, `pygltflib`, `pyktx` into the environment during configure.
- All binaries/DLLs land in `Build/Bin/<Config>/`. Each module copies its shaders to `Build/Bin/shaders/<Module>/` (shared by all configs; the folder is wiped before every copy, so a moved shader can't be picked up from a stale copy). Python scripts run from `Source/Python/pythonScripts/` (see `Source/Python/pythonScripts/.vscode/launch.json` for a debug entry point).
- There are no lint targets. The tests are described below, each with the changes it is for.

### Running

The `YAPT` executable loads `Source/Python/pythonScripts/default_bootstrap.py` (falling back to a relative path from `Build/Bin/<Config>/`), which launches a PySide6 `QApplication` (`yapt.app.Application`). Example scenes to load from the Python console/scripts live in `Source/Python/pythonScripts/examples/`.

### Tests

After a major change, run the tests below that are relevant to it, not all of them. For work that follows a plan with several steps or stages, do this when the whole plan is completed, not after each step.

### Smoke test

```
python Tests/Smoke/run_smoke_tests.py
```

It builds one tree with both backends (`Build/SmokeTest/All`; the first build is a full build, after that it is incremental), then runs `Tests/Smoke/smoke_test.py --backend <api>` once per backend in its own process. The smoke test loads `examples/load_random_shapes_scene.py` with a fixed seed, switches between BPT / BPT_WITH_NEE / BDPT, resizes the window (including a burst of rapid resizes), reads back a frame after every step to check that rendering is still alive at the right resolution, and then shuts down. A crash, failed assert, hang or failed check fails that backend. `--backends Vulkan`, `--skip-build` and `--config Release` narrow it down. Captures and the renderer's `OutputDebugString` log go to `Tests/Smoke/results/<api>/`; the last log lines are printed on failure.

The app runs fine from an agent shell this way: the harness (`Tests/IntegratorCompare/yapt_harness.py`) boots the `Application` from plain `python` against a build's `Bin/<Config>` (`YAPT_BIN_DIR`, backend from `YAPT_GRAPHICS_BACKEND`), starts with scene input locked, and switches debug CRT assert dialogs to stderr so a failed `assert` exits with code 3 instead of hanging on a modal box. `py_yapt.enableFailFastOnAssert(3)` makes that hold on every thread: an assert, CRT error or `abort()` ends the process with `TerminateProcess` (a normal exit from the render thread deadlocks in the atexit handlers). The Vulkan backend logs any VMA allocations still alive at shutdown by name before VMA asserts on them.

For refactors that must not change the image, `Tests/ImageRegression/image_regression.py` renders a fixed scene with every pipeline until `_DEBUG.Accumulation.MaxFrames`: `capture --bin-dir <Bin/Config> --backend <api> --out <folder>` before and after the change, then `compare <before> <after>`. The captures are gitignored, so take the baseline from the commit you start from.

`Tests/MeshLifetime/mesh_lifetime_test.py --bin-dir <Bin/Config> --backend <api>` swaps every render object's mesh while the new meshes' meshlet builds are still pending, deletes and recreates render objects, and then adds and deletes copies of a large mesh, checking frames and the process's dedicated GPU memory (deleted meshes have to give their memory back, also in realtime, where nothing traces). The path traced image of the end has to match the one from the start. Run it after touching meshes, render objects or acceleration structures.

`Tests/PrefixSum` is a C++ executable built with everything else (target `PrefixSumTest`). `Bin/<Config>/PrefixSumTest.exe [--backend DirectX12|Vulkan]` (both by default) runs `PrefixSumUtility` with every combination of its options and up to 5 million values and compares the buffers it reads back with sums calculated on the CPU. Run it after touching `PrefixSumUtility` or `common/prefixSum.comp`.

`Bin/<Config>/UploadTest.exe [--backend DirectX12|Vulkan]` (target `UploadTest`, `Tests/Uploads`) uploads into buffers before, during and right after `render()` while a compute load keeps the GPU several frames behind, reads the buffers back and checks that no upload was overwritten by a later one. Its own shader is copied to `Bin/shaders/UploadTest`. Run it after touching the upload helpers, the upload heaps or the order of `prepare`, uploads and submits in Gfx. Start about 5 instances at the same time: a single one on a free GPU can pass although upload memory is used again too early.

`Bin/<Config>/RangeAllocatorTest.exe` (target `RangeAllocatorTest`, `Tests/RangeAllocator`, CPU only) runs random operations on `CoalescingRangeAllocator` and on `AccelerationStructureMemory` (Gfx) and compares every result with a simple reference. Run it after touching either of them.

`Bin/<Config>/VertexGenerationTest.exe` (target `VertexGenerationTest`, `Tests/VertexGeneration`, CPU only) generates normals and tangents for meshes made in code, compares them with known values and checks that one and eight threads give the same bits. Release builds also print the time for a million triangles. Run it after touching `VertexGeneration.cpp`.

`Bin/<Config>/SkinningTest.exe [--backend DirectX12|Vulkan]` (target `SkinningTest`, `Tests/Skinning`) poses skinned meshes, reads back what a shader sees through their mesh entries (vertices, previous positions, bounds, meshlets) and compares it with skinning on the CPU. Its own shader is copied to `Bin/shaders/SkinningTest`. Run it after touching pose slots, the skinning pass, `BindlessMeshManager` or the mesh fetch functions in `materials/materialsCommon.hlsl`.

`Bin/<Config>/AnimationTest.exe` (target `AnimationTest`, `Tests/Animation`, CPU only) plays clips made in code and compares joint matrices and bounds with values calculated in double precision, checks the clock, stopping, fades, root motion, retargeting, pose ids, update rates and the limit of vertices, and that one and eight threads give the same bits. Release builds also print the time per pose. Run it after touching the `Animation` module.

`Tests/Animation/pose_slot_test.py --bin-dir <Bin/Config> --backend <api>` compares render objects with a pose slot with static meshes that were skinned with numpy, in `BPT_WITH_NEE`, `BDPT` and `Realtime (WIP)`, also as light sources. It checks that a held pose gives identical frames and renders no shadow page again, that images are the same after hundreds of refits, how many refits and rebuilds there were (from the log), and changes the pose every frame while it switches pipelines and creates and deletes objects and slots. Run it after touching pose slots or anything that reads them (render objects, acceleration structures, shadow invalidation).

`Tests/Animation/animation_test.py --bin-dir <Bin/Config> --backend <api>` compares characters from glb files with static meshes in the same pose, checks the stop switch (the clock and the pose are held, no shadow page rendered again), creates and destroys characters while others play, and checks static objects that are placed with node matrices and textures that are embedded in a glb. `Tests/Animation/gltf_samples_test.py` (same arguments) loads every glb in `ASSET_PATH/Local/models/AnimTests` and compares several times of every clip with `gltf_evaluation.py`, a second implementation of glTF animation and skinning that must not share code with the loader. Run both after touching characters, the `Animation` module or the glTF loading in `yapt/`. `Tests/Animation/import_test.py` (same arguments) loads the same character stored in every way that glTF allows (`tube_assets.py`) and compares the images. It also compares normal maps and boxes with tangents from the file and with generated ones, and a normal map with the same bumps in the vertex normals, seen from both sides of the surface. Run it after touching the glTF loading or how normal maps are applied. `Tests/Animation/playback_test.py` (same arguments) compares characters that are moved by root motion with ones that are placed by hand, sets the same times of the clock in two orders while characters fade, compares mixes and layers with poses that are blended in numpy, and checks the time scale. Run it after touching the `Animation` module or `CharacterManager`. `Tests/Animation/retargeting_test.py` (same arguments) compares clips on figures with other bones and proportions (`figure_assets.py`) with poses that `gltf_evaluation.py` retargets, checks that their feet stay on the ground, and checks root motion and settings. Run it after touching `Retargeter`, `BoneLabels` or `BoundClip`. `Tests/Animation/crowd_test.py` (same arguments) checks that a skinning group doesn't change the image compared with a pose per character, counts the poses in the log and in the `PoseSlots` view, and changes, creates and destroys members for some hundred frames while pipelines are switched. Run it after touching `CSkinningGroup`, `Motion`, `AnimationLayer` or the slots of `CharacterManager`. `Tests/Animation/update_rate_test.py` (same arguments) counts in the log how often characters get a new pose: at several distances, out of view, with an orthographic camera, with a scaled rate and with a limit of vertices. It checks that all characters reach the same time when the animation stops, and that poses with a low rate are refitted instead of rebuilt. Run it after touching the update rates, the screen sizes in `CharacterManager` or when held poses are rebuilt. `Tests/Animation/moving_objects_test.py` (same arguments) changes, creates and deletes random render objects for some hundred frames while pipelines are switched, makes every kind of change once more on its own, and compares the image with a scene that was created in the final state. It does the same with a few changes in a grid of 2400 objects, also while the pipeline is not queued. From the log it checks that no BLAS is built in realtime, and which shadow pages are rendered again. Run it after touching `RenderObjectManager`, `LightManager`, `SceneInstanceData`, the instances of the TLAS or anything else that only updates changed objects. `generate_test_assets.py` writes the glb files that the tests and `examples/load_animated_character_scene.py` use into `Tests/Animation/assets` (gitignored), `image_checks.py` is shared by the image tests of the folder, `Tests/Motion` and `Tests/RealtimeGI`. Only one process gets the debug log, so don't run two tests that read it at the same time.

`Tests/Motion/motion_test.py --bin-dir <Bin/Config> --backend <api>` reads consecutive frames of the `Motion` debug view: exactly no motion with a still camera, the motion of a turning camera compared with numpy, and no history in the first frame after a resize or after the pipeline was selected again. In the `Reprojection` view it checks how far the calculated positions are off and how often `findHistory` is wrong, while the camera turns, moves and jumps. In `examples/load_motion_test_scene.py` it checks the same for every moving object, that nothing else has motion (also 10 km from the origin), and the frames after objects stop, are created or deleted, get another mesh, or moved while the pipeline was not queued. Some of the objects bend with pose slots, share a slot, switch between slots and the undeformed mesh, or hold their pose for some frames, and a slot is deleted in the frame of the switch. In a grid other objects move in every frame. In 300 random frames (`random_scene.py`: objects, meshes, slots and the camera change, and the pipeline is left out for some frames) it checks every frame that can be compared, that the first frame after a gap has no history, and that showing the same two states again in another order gives the same motion. Run it after touching pose slots or skinning, `RealtimeFrameHistory`, `RealtimeInstanceMotion`, `RealtimeMotionStage`, `RealtimeSurfaceStage`, the object states in `RealtimeSceneResources`, `realtime/reprojection.hlsl`, `realtime/motion.hlsl`, `realtime/visibilitySurface.hlsl` or the realtime view constants.

`Tests/RealtimeGI/gi_test.py --bin-dir <Bin/Config> --backend <api>` compares the indirect light of the realtime pipeline with `BPT_WITH_NEE` (at 3.0 times the exposure, in linear values) in the interior scene with every type of light and below an environment map, checks the direction of the light with tilted normal maps, reads the `GIIndirect` view, checks how far the image is off after 16 frames with a small emissive sphere and with 600 lights, compares the averaged environment with the full one, and checks that the image stops changing after `Realtime.GI.SettleFrames`, starts again after a change, and that `OFF` is the same as before. It compares the mode `CACHE` with `REFERENCE` for every type of light, turns the camera away and back, checks that no light gets through a closed door and that the light in the room fades after it was closed, and reads in the log that no frame updates more cells than the budget. `--cases` selects some of it. Run it after touching anything in `realtime/gi/`, `RealtimeGIData`, `RealtimeLightTree`, `GIReferenceStage`, `GIEnvironmentStage`, `WorldCacheStage`, `GIPixelStage`, the indirect light in `realtimeLighting.frag` or `common/rayHits.hlsl`.

### Profiling

Tracy (`External/tracy`, a submodule pinned to a release tag: `git submodule update --init External/tracy`) is on by default (`YAPT_ENABLE_PROFILER`, `-DYAPT_ENABLE_PROFILER=OFF` removes it). It is built as `TracyClient.dll` so every module shares one profiler, on demand (nothing is collected until a profiler connects) and listening on localhost only. Connect with the Tracy GUI of the same version as the submodule tag. `Common/Profiler.h` has the macros: `YAPT_PROFILE_FUNCTION()`, `YAPT_PROFILE_SCOPE("literal")`, `YAPT_PROFILE_SCOPE_DYNAMIC(runtimeName)`, `YAPT_PROFILE_FRAME()` (once per `CRenderer::render`), `YAPT_PROFILE_SET_THREAD_NAME(name)` and `YAPT_PROFILE_IS_CONNECTED()`; without the option they compile to nothing. Tracy's crash handler is off so the fail fast assert handling stays in charge.

GPU timers (`GfxApiFunctions.inl`): `beginGpuTimer(h, cmd, name)` / `endGpuTimer` write timestamps into command buffers recorded between `executeBegin` and `executeEnd`, from any thread, while `setGpuTimersEnabled` is on (called from the render thread or while it is idle). Each frame slot has room for 2048 timers (`GpuTimerFrameStore`, shared by both backends). `getCompletedGpuTimers` returns the frame the last `executeBegin` waited for, unordered, and `getGpuClockCalibration` pairs a GPU timestamp with a QPC value (DX12 always, Vulkan with `VK_KHR/EXT_calibrated_timestamps`). Vulkan writes both timestamps at bottom of pipe and resets the queries on the host (`hostQueryReset` is a required feature). `Bin/<Config>/GpuTimerTest.exe [--backend DirectX12|Vulkan]` (target `GpuTimerTest`) checks them; run it after touching the timers.

The render graph wraps every node in a timer named after it (barriers included; PIX events on DX12, `VK_EXT_debug_utils` labels on Vulkan when the instance has the extension), and `SceneGpuData` times its acceleration structure build. `_DEBUG.Profiling.GpuTimers` (OFF by default) turns the timers on; while a Tracy profiler is connected, `GpuProfiler` (`Renderer/inc_private`) sends each completed frame to Tracy as zones of a calibrated GPU context ("GPU DirectX12" / "GPU Vulkan"), nested by their times, and recalibrates once a second. Without a calibration it logs a warning and sends nothing.

### Assets

Models/textures live outside the repo in `ASSET_PATH`, set by `[paths] asset_path` in `settings.cfg` at the repo root (default `../YAPTAssets`, i.e. a sibling of the repo; relative values resolve against the repo root). A gitignored `settings_local.cfg` with the same layout overrides it per machine. `yapt/settings.py` loads these and exposes `ASSET_PATH` / `resolve_asset_path()`; `Resources` and `SceneLoader` resolve relative paths against `ASSET_PATH` and use absolute paths as is, so scripts pass e.g. `"models/plane.glb"`. The asset folder is laid out as `models/` (single `.glb`s at the top, multi-file glTFs in their own subfolder) and `textures/` (`envmaps/`, per-material subfolders).

## Architecture

### Module dependency graph

```
Common  →  Gfx (headers)  →  Renderer  →  Scene ────────────┐
                                ┆         AssetLoader ──────┤
            GfxDx12.dll / GfxVk.dll       PathTracer ───────┤
            (loaded at runtime)           RealtimeRenderer ─┤
Common  →  Animation  →  Scene                              │
                                                            Python (embed) → py_yapt (pybind11 module) → pythonScripts (PySide6 GUI)
```

Each module is its own CMake target/subdirectory under `Source/` with its own `CMakeLists.txt`, public headers under `inc/<Module>/`, headers only the module itself sees under `inc_private/<Module>/` (a PRIVATE include dir), and implementation under `src/`:

- **Common** — static lib, compiled into every module. Allocators (`ArenaAllocator`, `ArrayIndexAllocator`, `RangeAllocator`, ...), containers (`Vector<T, InlineCapacity>`, `TightlyPackedArray`, `BubbleArray`, `StructureOfArrays`), `Atomic<T>`, threading (`JobSystem` behind the `JobScheduler` interface), `DynamicLibrary.h` (load a DLL next to the calling module), the intrusive refcounting base (`RCObject`/`RCObjectPtr`), logging (`Logger.h`), and `Math/` (GLM-based vector/matrix types, BRDF math, Sobol sampling tables). No dependency on any other YAPT module.
- **Gfx** — the graphics-API abstraction layer: a handle-based C-style API (`GfxApi.h`, opaque `*Handle` types from `GfxHandles.h`) plus a `RenderGraph` (nodes for compute/raytrace/swapchain/custom passes) built on top of it. The `Gfx` CMake target is headers only; the backends are two DLLs built from the shared sources plus `src/Dx12` or `src/Vk` (private headers in `inc_private/Gfx/Dx12`, `inc_private/Gfx/Vk`), see "Gfx backends" below.
- **Renderer** (shared/dynamic lib) — the policy-free host the pipelines run in. Public interface in `inc/Renderer/*.h` (`Renderer`, `Mesh`, `PoseSlot`, `Texture`, `Material`, `RenderObject`, `RenderPipeline`); implementation under `Shared/` (backend-agnostic: `CRenderer`, `MeshManager`, `MaterialManager`, `RenderObjectManager`, bindless resource managers, `LightManager`, `SceneGpuData`, `ShaderLibrary`, `CRendererConfiguration`). It owns the pipeline framework (`RenderPipelineBase`, `RenderStage`, `RenderPipelineManager` in `Shared/RenderPipeline/`), the common stages (tonemap, copy, swapchain, the internal `PresentPipeline`) and the utilities pipelines build on. Its shaders (`shaders/`: `common/`, `materials/`, `postprocess/`, `sharedIncludes/`) and `postProcessPipelineDefinitions.json` cover only those stages.
- **PathTracer** (shared/dynamic lib) — the path tracer: `PathTracerPipeline`, `PathTraceStage`, the backward / bidirectional path integrator substages, sample combining and denoising. Its only public header is `PathTracer/PathTracerModule.h` (`loadPathTracerModule(Renderer*)`), which registers its variables, shaders (`shaders/pathtracer/`, `pathTracerPipelineDefinitions.json`) and the `BPT`, `BPT_WITH_NEE` and `BDPT` pipeline types.
- **RealtimeRenderer** (shared/dynamic lib) — the realtime (visibility buffer + deferred materials) pipeline. `RealtimeRenderer/RealtimeRendererModule.h` (`loadRealtimeModule(Renderer*)`) registers `Realtime (WIP)`; shaders in `shaders/realtime/` (`realtimePipelineDefinitions.json`).
- **Animation** (shared/dynamic lib) — skeletons, skins, clips and their playback, evaluated on the CPU to joint matrices and bounds. Depends on `Common` only and knows neither glTF nor the renderer. Public interfaces in `inc/Animation/`, the `C` classes in `inc_private/Animation/`.
- **Scene** (shared/dynamic lib) — scene graph: `Scene`, `SceneObject`/`RenderableObject`, `CharacterObject`, `Transform`, `Camera`. Depends on `Renderer` (renderable objects wrap `Renderer` resources) and `Animation` (characters).
- **AssetLoader** (shared/dynamic lib) — glTF (via `tinygltf`) and texture (via `Ktx`) loading, plus a default disk-based `RendererCacheProvider` implementation. Depends on `Renderer`.
- **Python** — an embedded-Python host module (`Python` target) plus a separate pybind11 extension module `py_yapt` (`incBindings`/`srcBindings`) that exposes `Renderer`, `Scene`, `AssetLoader`, render pipelines and the module loaders (`loadPathTracerModule`, `loadRealtimeModule`) to Python. `Source/Python/pythonScripts/yapt/` is the actual application (Qt main window, camera controller, material/inspector views); `default_bootstrap.py` is the entry point invoked by `main.cpp`. `app.py` initializes the renderer with the configured backend, loads PathTracer then RealtimeRenderer (that order is the order of the `RenderPipeline` options), and `render_pipeline_selector.py` owns the `RenderPipeline` variable and queues the selected pipeline each frame.

### Public interface / implementation split

Nearly every module follows the same pattern: an abstract interface class with no prefix (`Renderer`, `Scene`, `AssetLoader`, `Mesh`, `Texture`, ...) declares the public API and lives in the module's top-level `inc/<Module>/` folder. A concrete implementation class prefixed with `C` (`CRenderer`, `CScene`, `CAssetLoader`, ...) lives under `inc/<Module>/Shared/` or `inc/<Module>/Impl/` + `src/`, inherits the interface, and marks its overrides `final`. Interfaces expose module-scoped `createX()`/`destroyX()` factory functions (not `new`/`delete`) annotated with a per-module `<MODULE>_MODULE_INTERFACE` macro (`DLL_EXPORT` when building that module, `DLL_IMPORT` for consumers — see each module's `CommonDefines.h`). Destructors are typically `protected` with the `destroyX()` free function declared as a `friend`, so callers cannot `delete` the interface pointer directly.

GPU/engine objects that need shared ownership derive from `Common/RCObject.h` (intrusive refcount, `AddRef`/`Release`) and are held via `RCObjectPtr<T>` (aliased `RCPtr<T>`), not `std::shared_ptr`.

`Gfx`'s own API (`GfxApi.h`) is a free-function, opaque-handle C-style API rather than an object interface (`createTexture(GfxApiHandle h, ...)`, `destroyTexture(GfxApiHandle h, TextureHandle)`, etc.) — this is intentional since it must be trivially bridgeable across the Dx12/Vk backend split.

### Gfx backends

- `Gfx/GfxApiFunctions.inl` is the single X-macro list of the API (`GFX_API_FUNCTION(returnType, name, (params), (args))`, every function takes the `GfxApiHandle` first). It generates `struct GfxApiTable` (one function pointer each) and the inline `Gfx::` wrappers, which call `h->api->name(h, ...)`. `GfxApiHandle_T` is `{ const GfxApiTable* api; void* backend; }`, so any module holding a handle calls the backend that created it. Overloads and default arguments can't live in the table: those entries are `GFX_API_FUNCTION_CUSTOM` with unique table names (`getTextureDesc`, `mapBuffer`, ...) and hand-written wrappers in `GfxApi.h`. Adding a function means adding it to the list and implementing it in both `GfxApiDx12.cpp` and `GfxApiVk.cpp` (`namespace GfxBackend`); bump `GFX_API_VERSION` when the table or a type it passes changes.
- Each backend DLL exports one C function, `yaptCreateGfxApi(GFX_API_VERSION, sizeof(GfxApiTable), config)`, which refuses mismatched versions. The node classes are not exported (methods called from outside Gfx are virtual or inline).
- `CRenderer::initialize` loads `GfxDx12.dll` or `GfxVk.dll` from its own folder (`RendererInitializeConfig::graphicsBackend`) and frees it after `destroyGfxApiHandle`; a missing DLL or entry point is a logged error and `initialize` returns false (`Renderer.init(...)` returns `False` in Python).
- `isInlineRaytracingSupported` tells whether compute and fragment shaders can use `RayQuery` (DirectX 12: ray tracing tier 1.1, Vulkan: always, the device requires it). `CRenderer::initialize` logs the result.
- DXC is loaded at runtime too: the Windows SDK `dxcompiler.dll` (+ `dxil.dll`) for DX12, and the Vulkan SDK's `dxcompiler.dll` (SPIR-V codegen) copied in as `dxcompiler_vk.dll` for Vulkan, so both fit in one `Bin` folder.

### Module boundaries: no STL

No STL type crosses a DLL boundary (Gfx↔Renderer, Renderer↔{PathTracer, RealtimeRenderer, Scene, AssetLoader, py_yapt}, Scene↔py_yapt), so modules don't depend on being built with the same STL. What may cross: pointer + count, `const char*`, fixed-size arrays, PODs, handles, `Common/Vector.h`, `Common/Atomic.h` and abstract interfaces. Exported classes are one of:

1. **Opaque, only used through a pointer by other modules** (`CRenderer`, the managers, `CRendererConfiguration`, `RenderView`, `ShaderLibrary`, ...): may keep private STL members, but export individual methods (`<MODULE>_MODULE_INTERFACE` on each method, never the whole class), every method another module calls is out of line (an inline getter bakes the STL member layout into the caller), no STL in signatures, and other modules never construct, embed, derive from or `sizeof` them. They are listed in `Tools/abi_allowlist.txt`.
2. **Derived from or held by value in another module** (`RenderPipelineBase`, `RenderStage`, the utility helpers): no STL members (use `Vector`/`Atomic`/fixed arrays), methods out of line.
3. **Header-only templates/inline code**: may use STL internally but never hand an STL object to another module.

An object is freed by the module that allocated it (virtual destructors for polymorphic types, `createX`/`destroyX` pairs otherwise). `Vector` uses `malloc`/`free`, which all modules share through the dynamic UCRT. Module-internal headers go in `inc_private/<Module>`. Run `python Tools/check_abi_headers.py` (or `--module X`) after touching public headers; C4251 stays enabled.

### Render pipelines

- A pipeline is a `RenderPipeline` (public, `RCObject`); implementations derive from `RenderPipelineBase` and compose `RenderStage`s. Modules register pipeline types with `Renderer::registerRenderPipelineType(name, factory, userData, variables, variableCount)`; `createRenderPipeline(name)` returns an `RCPtr`. `variables` are the renderer variables that only some pipelines read, see "Renderer variables".
- Every frame the submitting thread calls `queueRenderPipeline(pipeline, {order, isOutput})` before `render()`; nothing queued means nothing runs. The output pipeline declares its result with `RenderPipelineBase::setOutput` as an RGBA8_SRGB `FinalColor` at render resolution, and the renderer-owned `PresentPipeline` copies it to the swapchain (black when there is no output). Readback reads the output pipeline's `FinalColor`.
- The manager lazily `initialize`s pipelines it hasn't seen, runs `prepare` in queue order then the present, runs `update`/`prepareExecute` serially (graphs hand resource states to the next), records `execute` in parallel, and submits once. Scene acceleration structures are updated once per frame by `SceneGpuData` and submitted ahead of the pipelines. A pipeline that traces calls `requestAccelerationStructures()` in the `prepare` of every frame. In frames without a request nothing is built.
- A pipeline whose only remaining reference is the renderer's is retired at the next handover and shut down once the frames it was recorded into have completed, so switching never waits for the device. Python drops its pipelines before `renderer.shutdown()`.
- Change detection uses monotonic version counters (`getViewVersion`, the managers' versions): a consumer stores the last version it saw, so a pipeline that skipped frames still sees the change.

### Renderer variables

Variables are registered at runtime: Renderer registers its own (`Shared/RendererVariables.h`: render resolution, world, tonemap, `_DEBUG.Accumulation.*`), each module registers its own when it loads (`PathTracerVariables.h`, `RealtimeVariables.h`), and Python can register more (`registerOptionsVariable`/`registerFloatVariable`/`registerIntVariable`; registering an existing name with the same type returns the existing variable, with another type it logs an error, returns nullptr in C++ and raises `RuntimeError` in Python). `CRendererConfiguration::registerFloat/Int/Options/Texture/Buffer` return typed handles (`FloatVarHandle`, ...) that stages cache and read on the render thread, so there are no per-frame name lookups. There is no unregister; variables live until shutdown. Variable names are used by the Python UI and the tests, so keep them stable.

A pipeline type declares the variables that not every pipeline reads, by name or by group (`Denoise` covers every `Denoise.*`), also those that Renderer registers (`_DEBUG.Accumulation`, `Culling`). The lists are in `PathTracerModule.cpp` and `RealtimeRendererModule.cpp`, a new variable outside of the listed groups has to be added there. The renderer variables window (`yapt/renderer_vars_window.py`) shows what the selected pipeline declares under "Renderpipeline settings", hides what only other pipelines declare, and shows everything that no pipeline or every pipeline declares under "Common". The parts of a name become submenus, `Generic` and `Realtime` add no level.

### Mesh entries and meshlets on the GPU

`BindlessMeshManager` gives every mesh one range in the mesh entry buffer (one `MeshEntryGPU` per submesh) and one in the meshlet buffer, both handed out by a `CoalescingRangeAllocator`. The entries stay in place for the whole life of the mesh, so an entry index can be kept across frames. The meshlets only move when their number changes, and then the mesh's entries are written again. `update()` uploads only the ranges of the meshes in the last commit's change lists. It writes a whole buffer again, at the same offsets, when more than 64 separate ranges changed, when a commit was missed, or when the buffer was full and got recreated with at least twice the capacity. Because of the last case the buffer views have to be taken again every frame.

Pose slots have ranges in the same two buffers: one entry per submesh of the slot's meshes in order, and the meshlets in the order of the entries. A slot's entry points to its skinned vertices, `MeshEntryGPU::poseSlot` is the slot id + 1 (0 for meshes) and `skinnedFrame` the frame that skinned it last (`0xFFFFFFFF` for meshes). `previousPositionBuffer` has the positions from before that and stays the same as long as the slot lives (invalid for meshes).

### Missing normals and tangents

`generateVertexAttributes` (`Renderer/VertexGeneration.h`, in Python `py_yapt.generateVertexAttributes`) generates flat normals for primitives without normals and MikkTSpace tangents (meshoptimizer) for those with uvs. All primitives of a file go into one call, which runs in jobs on threads of its own. It makes new vertices, because corners with different normals or tangents can't share one, and returns the old vertex that each was made from. `MeshLoader.add_missing_data` runs it before any mesh of the file is created. It copies the other attributes, joints and weights included, to the new vertices and puts all primitives of a mesh into the same buffers, so that they stay submeshes of one mesh.

- Generated tangents have the handedness of those in files: `cross(normal, tangent.xyz) * tangent.w` points along -v.
- Normal maps follow glTF: green points up in the image (OpenGL convention), along `cross(normal, tangent.xyz) * tangent.w`. `fetchMeshTangent` returns the sign in `w`. The map is applied with the normal of the mesh, and the result is turned around on the back side of a surface. Tangents made in code need the same handedness, and maps in the DirectX convention have to be converted.
- Meshes without uvs have no tangents, and meshes made in code may lack them. `fetchMeshTangent` returns a constant for those, so shaders don't need to check.

### Render objects

`RenderObjectManager` keeps the committed render objects without gaps, so an object's data index changes when another one is destroyed. Per frame work should grow with the number of changed objects:

- `getModifiedReasons` has the `RENDEROBJECTSTATE_*` flags of every modified object. `getAllChangeVersions` has the version of each object's last change, for consumers that missed a commit. `getLayoutVersion` only moves when objects are created or destroyed or get another mesh, so data indices and instance offsets stay valid until then.
- Setting the transform that an object already has is not a change.
- Bounds and inverse matrices are only calculated for created and modified objects and for the ones whose pose slot was skinned again, and for all objects when any mesh was modified. The bounds of an object can therefore change without the object being in the modified list.
- Everything per instance (render object * submesh) is found with an `InstanceChangeTracker`. Each consumer has its own. It keeps the first instance of every object and returns what changed since the consumer's last update as at most 64 ranges of objects, no matter how many frames were skipped. A new layout means everything.
- `SceneInstanceData` (one per pipeline) keeps its buffers and writes only those ranges. All instances are written again when the layout or any material changed, because the entries of materials move. The buffers may be replaced by larger ones, so take the views again every frame.
- `RealtimeSceneResources` keeps a `RenderedObjectState` per object, indexed by the object's id: what this pipeline showed in the last frame it rendered. It only compares the objects in the change lists with their state, and all of them when a mesh was modified or a commit was missed. The shadow invalidation and the motion of objects both come from this comparison.
- `LightManager` gathers the emissive submeshes again when the layout version moved, a material changed, or an object got other materials, and then moves `getLightReferenceVersion`. The mesh decides how many submeshes an object has: surplus materials are ignored, and submeshes without a material of their own use the last one (`getMaterialIDForSubmeshIndex`).

### Pose slots and skinning

A `PoseSlot` (`Renderer::createPoseSlot`, submitting thread) is one pose of one or more skinned meshes that share their joint matrices. `setPose` may be called from any thread between two `render` calls. `PoseSlotManager` commits the slots after the meshes. `getVersion` moves when the set of slots changes, `getPoseVersion` and `getPoseVersionForId` when something is skinned again, so a new pose never looks like a scene change. A slot is also skinned again when one of its meshes was modified.

The skinned vertices live in pages of 64 MB (`SkinnedVertexMemory`) that are bindless buffers like those of a mesh. `SkinningPass` belongs to `SceneGpuData` and has a render graph of its own, which is created when the first slot is skinned and only runs in frames with something to skin. It is submitted ahead of the acceleration structure builds and the pipelines. Two rules come with it:

- No other render graph may bind the pages, the mesh entry buffer or the meshlet buffer in a slot. The last nodes of the skinning graph leave them readable for every shader stage and for acceleration structure builds, and everything else reads them through descriptors only.
- The vertices are overwritten in place. This is safe because the pass always uploads, and a frame that uploads starts on the GPU after the previous one has finished.

Every slot also keeps the positions from before it was skinned last, so a skinned vertex takes 52 bytes (positions twice, normal, tangent). `skinVertices.comp` copies them right before it writes the new ones. When a slot is skinned for the first time (`PoseSlotInternal::isFirstSkinning`) both are the new positions, because the memory may still hold vertices of a deleted slot. They are the positions of the previous frame only if `skinnedFrame` is the current frame. In all other frames the slot didn't change, and its current positions are also the previous ones. `SceneGpuData::hasSkinningWork` tells from a pipeline's `prepare` on whether any slot gets new vertices in this frame.

A render object shows a slot after `setPoseSlot` (`RenderObject`, `RenderableObject`, Python), if its mesh is one of the slot's. Otherwise an error is logged and it shows the undeformed mesh. `RenderObjectManager::getAllPoses` has the slot of every object, and `BindlessMeshManager::getFirstEntryIndex` gives the mesh entry of what the object shows. Code that needs geometry on the GPU has to use that entry, never the one of the mesh. Object bounds follow the pose. Each slot has BLASes of its own, which are refitted or built again in place when its pose version moved. The path tracer only restarts accumulation for a new pose, and `RealtimeSceneResources` invalidates the shadow pages around the old and new bounds of the casters that changed.

The `PoseSlots` debug view shows one color per slot, darker when it was not skinned in this frame, and gray for objects without one. `examples/load_pose_slot_scene.py` is the test scene, its mesh comes from `yapt/bending_tube.py`.

`_DEBUG.Skinning.LogStats` logs the slots, their pages, how much was skinned, and the refits and rebuilds of their BLASes.

### Acceleration structures

`SceneGpuData::updateAccelerationStructures` runs after the pipelines' `prepare` and before `executeBegin`. It decides what to build, allocates and destroys structures and uploads the instances. `recordAccelerationStructureUpdates` only records the builds, after `executeBegin` and after the skinning. Once anything has asked for them, frames without a request release the BLASes of changed and deleted meshes and slots, and the next frame with one builds everything that is missing.

- There is one TLAS for the whole session. It keeps its memory and its instance buffer, is built again in place, and is only replaced by a larger one when the instances no longer fit. Changed render objects only write their own instances. All instances are written when the set of BLASes, the layout or an alpha mask changed. The instance id is the index in `SceneInstanceData`, and all instances use the first hit group record, so a closest hit shader reads what it needs with `InstanceID()`. A BLAS that was built again in place keeps its address, so then the TLAS is only built again.
- A slot whose pose changed gets its BLASes refitted (`AccelerationStructureHelper`): the tree stays, only its boxes are updated. After `RayTracing.PoseSlots.MaxRefits` refits (30, 0 always rebuilds and ignores the budget) it is built again. Per frame slots with at most `RayTracing.PoseSlots.RebuildTriangleBudget` triangles (200000, but always at least one slot) are rebuilt, the ones with the oldest build first, the others are refitted until it is their turn. A pose that was held for 60 frames is rebuilt once if it was refitted since its last build. That changes no version, so accumulation goes on. New slots and slots whose mesh was modified are always built, without counting towards the budget.
- A refit needs a BLAS that was created with `allowUpdate`, and only the vertices may have changed since its last build.
- BLASes are placed in shared blocks of 32 MB (`AccelerationStructureMemory`, private in Gfx, used by both backends), larger ones get a block of their own. The range of a destroyed BLAS is handed out again after the frames in flight have finished (`startFrame`, called by `executeBegin`), and empty blocks are released. Allocating, destroying and building structures is limited to the thread that calls `executeBegin`.
- All builds share one scratch buffer. It grows to 64 MB at most unless a single structure needs more, and is replaced by a smaller one (4 MB at least) when all builds of 60 frames needed less. Builds that don't fit are split into batches with a barrier between them.
- Every build call starts with a barrier that waits for earlier builds and ray tracing, also of the frames before, and ends with one for whatever reads the structures. Callers need no barriers between BLAS and TLAS builds.

### Animation

An `AnimationSystem` has the clock and creates `Animator`s, which play clips on a skeleton, in one or more layers. `update(seconds, jobs)` evaluates the poses that changed and returns them as lists of joint matrices (the layout of `PoseSlot::setPose`) that are valid until the next update, with the animators that got another pose id and the ids that nobody uses anymore.

- The time within a clip is always calculated from the clock and never added up, so the same clock time gives the same pose.
- A `Motion` is one clip, or several (`playMix`) whose loops stay in step. They run at the weighted average of their loops per second, and `setMixWeights` changes the weights with a fade. An `AnimationLayer` has a motion and the one that fades out.
- Layer 0 is the base, on top of the rest pose. `addLayer` puts more on top, with a weight and a `BoneMask`. `OVERRIDE` layers replace the pose below, bones that their clips don't animate keep it. `ADDITIVE` layers add the difference between their clip and a reference pose (`PlaySettings::referenceClip`, `referenceTime`), which is converted once and kept in the clip. Above the base a clip that doesn't loop fades out at its end unless `holdAtEnd` is set.
- A pose is a `PoseRecipe` (`PoseEvaluation.h`): steps that average their `PoseSource`s per bone and put the result on top of the pose, or into a snapshot. It is evaluated when the recipe differs from the last evaluation, or after `play`. Stopping, seeking while stopped, speed 0 and clips that have ended need no code of their own because of that.
- A clip is converted to 60 samples per second (`BoundClip`) by the first update that plays it. Playback only reads the samples.
- `PlaySettings::fadeDuration` fades from the pose before into the clip. Both go on during the fade. A fade that interrupts another one begins at a snapshot, which the jobs of the next update calculate from the sources that `play` stored.
- Root motion (`Animator::setRootMotion`): `KEEP` plays the clip as it is, `EXTRACT` takes the movement on the ground plane (and with `withTurning` around y) out of the pose and returns it in `AnimationUpdateResult::rootMotions`, `REMOVE` only takes it out. The movement is always calculated between two times of the clock, so setting the clock back undoes it. Movements of zero are never returned. A mix moves by the weighted average of its clips, layers above the base never move the character.
- A clip can play on any skeleton that has bones in common with its own. If names, hierarchy and rest pose are equal it is copied, otherwise a `Retargeter` (one per pair of skeletons) converts it when it is first played, in the same jobs. Playback doesn't know the difference.
- Bones are matched by `RetargetSettings::overrides`, name, name without prefix, separators and case, and role (`BoneLabels.cpp`: tables of names, plus rules for the structure). `AnimationSystem::getRetargetReport` has the result.
- Retargeting works in model space: every matched bone turns from its rest pose like the source, and is first aligned to point like the source in the rest pose. Feet, toes, the head and bones above the hips are not aligned. The hips move by the movement of the source times the ratio of the leg lengths, other bones keep their translation (`movingBones` are the exception), and scale is ignored.
- `setRetargetSettings` also changes clips that are playing. A `BoundClip` never changes after its conversion, new settings make a new one.
- Members of a `SkinningGroup` (`createSkinningGroup`, `Animator::setSkinningGroup`) share poses, see below. Everybody else has a pose id of their own.
- The work runs in at most `MAX_JOBS_PER_UPDATE` jobs, which take no locks and allocate nothing. The caller resets its `JobSystem` before each update.
- The system, its animators and the clips they play belong to one thread.

Skinning groups (`CSkinningGroup`):

- Members are of the same kind when they have the same share key (`createAnimator`), clip, loop and root motion settings, and speeds in the same step of `speedTolerance`. A kind shares as soon as it has more than `maxUniquePoses` members, until it has fewer than three quarters of that. Members with a mix never share, the ones with a visible layer above the base don't either and aren't counted.
- A kind that shares has at most `maxUniquePoses` buckets, evenly spaced times of the clip that are functions of the clock. `Motion::follow` takes a member to its nearest bucket, 10 % faster or slower than the bucket, or at once if it was just created or sought. A clip that doesn't loop waits for the next bucket to begin.
- Members show the same pose when they have the same `PoseKey` (the bucket, or both buckets and the time of a fade). Equal keys have to mean equal recipes, so whatever changes the pose of the base layer has to be part of the kind.
- Members on their way to a bucket and fades take at most `maxUniquePoses` poses more per group. Beyond that members jump to their bucket and fades are skipped.
- The poses of a group can have an update rate and are held between their updates, see below.
- `applyRules` runs before the clock moves, and only does something when a member changed. `assignPoses` runs after that for active members, which are the ones that fade, are on their way, or whose clip hasn't ended. Both run on the thread that calls `update`.

Update rates (`CAnimationSystem::collectDuePoses`):

- `SkinningGroupSettings::updateRate` is the number of evaluations per second of a group's poses, 0 means every update. It falls linearly to `minUpdateRate` when the size on screen (`Animator::setScreenSize`) is below `fullRateScreenSize`. A shared pose has the size of its largest member. `setUpdateRateScale` scales the rates of all groups.
- Every pose has a progress that grows with real time, not with the clock. It is due at 1 and keeps the rest, and new poses begin at different values, so the due times stay evenly spread. This only decides when a pose is evaluated. What it shows is always calculated for the time of the clock.
- These don't wait: animators without a group, new poses, poses that an animator has just joined (it could go back in time otherwise), changes like `play`, and all poses while the clock is stopped and in the update after `setTime` or `step`. So everybody has the same time then. Root motion is applied in every update.
- `setMaxVerticesPerUpdate` limits the vertices of all evaluated poses. Everything that doesn't wait counts towards it. The due poses go in the order of the time since their last evaluation times their size on screen, and the size counts as at least 0.02, so everyone gets a turn. At least one of them is evaluated in every update.

### Characters

A `CharacterDefinition` (`createCharacterDefinition`) has a skeleton, its skins and the parts, which are meshes with the index of their skin. A `CharacterObject` (`Scene::createCharacterObject`) has an `Animator` and a `RenderableObject` per part below its transform.

`CharacterManager` (`Source/Scene/inc_private`) owns the `AnimationSystem` and a `JobSystem` of its own. It runs in `CScene::update`, after the listeners and before the changed objects are refreshed. Every pose id has one pose slot per skin, and all characters with the same pose id show the same slots. Slots that nobody needs anymore are kept for two seconds for the next pose of the same definition.

`CharacterManager` applies root motion to the character's transform, with its scale. In Python: `character.play(clip, loop, speed, startTime, fadeDuration)` and `character.setRootMotion(RootMotionMode.EXTRACT, turning=True)`. Mixes and layers: `character.playMix([walk, run], weights=[0.7, 0.3])`, `layer = character.addLayer(LayerMode.OVERRIDE, mask=scene.create_bone_mask(asset, ["mixamorig:RightArm"]))` and `character.play(wave, layer=layer)`. `examples/load_blending_scene.py` is the test scene.

A character can play clips that are made for another skeleton. The first time, the console shows which bones match. `scene.set_retarget_settings(clip, asset, bones={"Hand.L": "hand_l"}, moving_bones=[...], turn=90.0)` changes how clips of the clip's skeleton play on the asset's, and `scene.get_retarget_report(clip, asset)` returns the matches. `examples/load_retargeting_scene.py` is the test scene.

Crowds: `group = scene.create_skinning_group(max_unique_poses=32, update_rate=30, min_update_rate=10, full_rate_screen_size=0.25, speed_tolerance=0.1)` and `character.setSkinningGroup(group)`, `None` leaves the group. `CharacterManager` passes the definition as the share key, so only characters of the same asset share. `_DEBUG.Animation.DisableSharing` gives every member a pose of its own at the same time, so it must not change the image (with an update rate only while the animation is stopped). `examples/load_crowd_scene.py` is the test scene.

`CharacterManager` calculates the size on screen from the sphere around the last pose and the main camera, 0 outside of the view, for the members of groups that need it. `Animation.UpdateRateScale` and `Animation.MaxSkinnedVerticesPerFrame` (0: no limit) are passed on to the `AnimationSystem`.

`Animation.Playback` (`Playing`, `Stopped`) is the only switch for all characters. The menu entry "Stop animations" (Ctrl+P) and `scene.set_animation_playing` in Python set this variable. `Animation.TimeScale` is the speed of the clock, `scene.set_animation_time` and `scene.step_animation` move it to exact times, also while it is stopped. `_DEBUG.Animation.LogStats` logs the characters, their poses, how many of them are shared, were evaluated or had to wait, and the time.

The glTF side is Python only and does nothing per frame:

- `Resources.load_character(path)` returns a `CharacterAsset` for `scene.create_character(name, asset)`, `Resources.load_animations(path)` the clips of a file by name. A clip can come from another file. `SceneLoader.load_scene_gltf` creates the characters of a file and plays their first clip.
- `yapt/animation_loader.py`: the joints of the skins and all nodes above them are bones. The nodes above them that never move only place the character: their translation becomes the position of the character, their rotation and scale stay in the skeleton.
- `yapt/rigid_parts.py`: a mesh without a skin that is carried by a joint or an animated node becomes a part whose only joint is the nearest moving node. It changes the glTF in memory (`prepare_moving_meshes`) and has to run before anything loads the meshes of the file. It also marks meshes whose joints mirror, and `mesh_utils.py` turns their triangles around.
- Lights below a moving bone are attached to the character by `load_scene_gltf`, at the rest position of the bone. They don't follow the bone, and characters that are created from the asset later have none.
- `yapt/mesh_utils.py` puts joints and weights into a vertex buffer of their own, in the layout that pose slots need. Sparse accessors and 8 bit indices are converted, missing indices, normals and tangents are generated (see "Missing normals and tangents").
- `yapt/gltf_utils.py` (`GltfReader`) reads accessors, embedded images and node transforms. Loader code should not read buffers of the file in another way.
- Embedded images (PNG and JPEG) are written to the texture cache folder as `embedded_<hash of the content>` and then loaded like external files.
- Scene objects live as long as something in Python refers to them, so don't store characters or their parts in long-lived objects other than `SceneWrapper`.

### Shaders

`ShaderLibrary` keeps an ordered list of source roots (Renderer's `shaders/Renderer` first, then each module's as it loads). `loadPipelineDefinitions(json, sourceRoot)` compiles eagerly; a stage's `sourceFile` resolves against its own root first, then the other roots. DXC gets the absolute file path as the source name and every root as `-I`, so an include resolves next to the including file first, then against the roots in order. Cross-folder includes are written root-relative (`"common/x.hlsl"`, `"materials/x.hlsl"`, `"sharedIncludes/x.h"`), and module shader trees use their own top-level folder (`pathtracer/`, `realtime/`) so they never collide with Renderer's. The include graph only points from the modules into Renderer.

`materials/materialEvaluation.hlsl` (`evaluateSurface`) is the material evaluation shared by the path tracer and realtime. The includer provides the color type first: `MaterialColor` from `spectralDistribution.hlsl` (spectral) or `materials/materialColorRGB.hlsl` (`float3`). `materials/materialFeatures.hlsl` lists the `MATERIAL_FEATURE_*` defines that compile parts of it out. They all default to on; a shader that wants only a few layers sets `MATERIAL_FEATURES_DEFAULT=0` and turns on the ones it needs. `MATERIAL_SCHLICK_METAL_FRESNEL` (default 0, not tied to `MATERIAL_FEATURES_DEFAULT`) replaces the metals' complex IOR Fresnel with Schlick from albedo to the specular tint; `realtimeLighting.frag` turns it on. To evaluate several directions for one `wo` (realtime lights), call `makeSurfaceLayers` once and pass the result to `evaluateSurface`; the overload without it is for a single direction (path tracer). `realtimeLighting.frag` uses the opaque base only (metalness on, the rest off in `realtimePipelineDefinitions.json`) and sets `MATERIAL_TEXTURE_GRADIENTS` so the shared material fetch picks mips from the uv derivatives.

`common/rayHits.hlsl` has what a shader needs to trace rays with `RayQuery`, for every module: `spawnRayOrigin`, `alphaTestPasses`, `PROCEED_ALPHA_TESTED`, `calculateHitPositionWS` and `fetchRayHit`. `fetchRayHit` returns the position, both normals, the albedo and the emission of a hit in world space. It turns the normals of two-sided surfaces towards the ray, makes the back of a one-sided surface black, applies the emission focus, and picks the mips from the width of the ray at the hit. It has to give the same values as `fillSurfaceDefRGB` of the path tracer.

`examples/load_interior_gi_scene.py` is the test scene for indirect light, two rooms with a door between them. All its materials are diffuse, so that the path tracer and realtime can show the same image. Tests set its constants with the `replacements` of `TestHarness.load_scene` and move the door and the light with `interior`. `examples/load_cornell_box_scene.py` is a smaller one: a Cornell box whose only light is an emissive tile.

### Realtime light culling

Lights are culled in two steps. `m_lightCullingStage` (a `CullingStage` over the lights' AABBs) tests them against the frustum and the depth pyramid and writes one visible list. `RealtimeLightGridStage` then divides the view into froxels (64x64 pixel tiles, 32 exponential depth slices, `realtime/lightGridTypes.h`) and writes a bitmask per froxel over the slots of that list. The grid covers the whole depth range, not only the visible surfaces, so transparent surfaces can use it too.

A pass that needs the lights at a position takes the visible list (t27) and the grid (t58) as inputs, includes `realtime/lightGrid.hlsl` and loops with `beginFroxelLights` / `nextFroxelLight`. `shadowMarkRequests.comp` instead ORs the mask words over the wave, so that its lanes handle the same light together and merge their atomics. `Realtime.Lights.FroxelCulling` OFF puts every visible light into every froxel, which must not change the image. The `FroxelLights` debug view shows the lights listed per froxel, `LightCount` the ones reaching the pixel. `examples/load_many_lights_scene.py` is the test scene.

### Realtime frame history and reprojection

`RealtimeFrameHistory` (owned by `RealtimeSceneResources`) knows whether this pipeline also rendered the frame directly before this one at the same resolution, and the camera it had there. Without a history the previous camera in the view constants is the current one, and nothing from the previous frame may be used.

- Shaders include `realtime/reprojection.hlsl`. `reprojectPixel` takes a pixel, its depth and its displacement (previous minus current world position), `reprojectPoint` the previous position of any point. Both return the position on the previous frame's screen and whether it can be used.
- `loadDisplacement` reads the displacement of a pixel from the target that `RealtimeMotionStage` writes (`REALTIMEMOTION_STAGE_CONNECTION_DISPLACEMENT`). Never read that target in another way: in frames in which nothing moved nobody writes it, and `loadDisplacement` returns 0. `w` is not 0 where the surface has no previous position.
- `surfaceDisplacement` (`realtime/motion.hlsl`) gives the displacement of any point on an instance, also of points that no pixel shows. It needs the triangle and the barycentrics only for instances for which `isSurfaceDeforming` returns true.
- `clipToPrevClip` is exactly the identity while the camera stands still, so a point that did not move stays exactly on its pixel. Otherwise it is calculated in double precision. Don't calculate the motion of the camera from world positions.
- Pixel positions are centers (.5), like `SV_POSITION`.
- The world position of a pixel is more exact as camera position + `viewRay` * view distance than with `clipToWorld`, whose distance is off by up to 0.06 % (near plane 0.1, far plane 1000).
- `history.y` in the view constants is the frame index to compare with `MeshEntryGPU::skinnedFrame`.
- `findHistory` tells which of the four texels around a previous position showed the same surface: bilinear weights, 0 for texels that can't be used. It compares the plane through the point with the previous frame's distances (from `RealtimeSurfaceStage`, see below), with a tolerance of 1.5 pixels (`MOTION_PLANE_TOLERANCE`). It can't see changes of light or material, or another object in the same plane.
- `fetchVisibilitySurface` (`realtime/visibilitySurface.hlsl`) gives the position, triangle normal, barycentrics and indices of a pixel of the visibility target. Take the instance index from `getVisibilityInstanceIndex`, because the `CullPhase` view uses the highest bit of it.

Moved and skinned objects (`RealtimeInstanceMotion`):

- Every instance has a word: `MOTION_NO_PREVIOUS` for a new object or another mesh, otherwise the index of its object's record + 1, or 0 without a record. `MOTION_DEFORMS` is set in addition while the object shows a pose slot, and in the frame in which it goes back to the undeformed mesh.
- An object has a record in frames in which its matrix or its first mesh entry changed. It has the previous minus the current object to world matrix, subtracted on the CPU so that it stays exact far from the origin, and `meshEntryDelta`, which leads from the current mesh entry to the one of the previous frame.
- The previous positions are the `previousPositionBuffer` of the previous frame's entry if its slot was skinned in this frame, otherwise its `positionBuffer`. Always take `skinnedFrame` from the previous frame's entry, not from the current one.
- The entry and the vertices of the old slot have to be valid in the frame of a switch. `RenderObjectManager` guarantees that: it keeps the old slot until the commit that contains the switch, so `PoseSlotManager` deletes it in the next one at the earliest.
- Only the records of this frame and the words that changed are uploaded, and all words when the layout version moved or there is no history. A frame without a history has no records.
- The compute node `motionVectors` runs right behind the material pass, and records nothing in frames in which no object moved and no slot was skinned (`RealtimeFrameHistory::haveSurfacesMoved`).
- The displacement target has half floats. The motion of a surface that jumps by 100 pixels in one frame can be off by up to about 0.05 pixels.

Distance and normal per pixel (`RealtimeSurfaceStage`, node `surfaceHistory`): the distance along the view direction (0 for the sky) and the interpolated normal on the camera's side, for this frame and for the previous one.

- Read them with `loadPixelSurface` or `loadViewDistance` (`realtime/surfaceHistory.hlsl`). `packNormal` and `unpackNormal` in there are for all normals that shaders store.
- Two textures swap roles every time the pass runs. Every reader gets its edge from the stage, `REALTIMESURFACE_STAGE_CONNECTION_CURRENT` or `_PREVIOUS`, so readers don't have to know each other. Take the views again every frame, after the update of the stage.
- The previous one may only be read when `surfaceHistoryIsValid` returns true (`RealtimeFrameHistory::hasPixelSurfaces` in C++), `isValid` is not enough. `findHistory` checks it itself.
- It only runs while `RealtimeSurfaceStage::hasUsers` returns true: GI is on, or the `Reprojection` view is selected. Otherwise its textures have a single pixel. A new user has to be added there. It stops one frame after GI has settled, because both textures stay right as long as nothing changes.

`RealtimeMotionStage` also copies the visibility target at the end of the frame while the `Reprojection` view is selected. Rules for this history texture, and for others that are read before they are written:

- They are overwritten in place. Like the skinned vertices this relies on frames that don't overlap on the GPU.
- All nodes that use one have to be connected in a chain: reader, reader, writer. Vulkan allows only one slot per texture without an input edge. A new reader goes to the front, before the debug resolve.
- They may only be read when `RealtimeFrameHistory::isValid` returns true and the stage that writes them ran in the previous frame. Instance indices and triangle numbers of the previous visibility also need the same layout and mesh versions (`isVisibilityHistoryValid`).

The `Motion` debug view is black where a point is on exactly the same pixel as in the previous frame. Otherwise the color is the direction and the brightness the length, and white means that there is no previous position. `_DEBUG.Motion.LogStats` logs the frames without a history and the reason, and the moved objects, written words and uploaded bytes.

The `Reprojection` debug view (`realtime/reprojectionCheck.hlsl`) finds where the previous visibility target showed the uv of a pixel and compares that with the calculated position. Black to white is an error of 0 to 1 pixel, green a correct rejection by `findHistory`, red a wrongly accepted and yellow a wrongly rejected texel. Blue means no previous position, dark blue that the pixel can't be compared (sky, edges of triangles, tiny triangles, meshes without uvs).

### Realtime global illumination

`Realtime.GI.Mode` replaces the constant ambient light (`Realtime.Lighting.Ambient`) by indirect light, also for metals. It is `OFF` by default, then no acceleration structure is requested, the passes record nothing and their textures have a single pixel. `REFERENCE` follows complete paths from every pixel (`GIReferenceStage`, `realtime/gi/giReference.comp`, `_DEBUG.GI.ReferencePaths` per frame) and averages them. The faster modes are compared with it. `CACHE` shows the cells of the world cache (see below) as visible blocks. It is a step on the way to screen probes, which will use the same cache. Without ray queries every mode acts like `OFF`, and a warning is logged.

- The unit is the light value: irradiance / pi, without the albedo of the surface. It is the plain average of what rays with a cosine distribution bring.
- A mode writes two textures for the lighting pass: `giLight`, the light value for the interpolated normal, and `giDirection`, the average direction of the light (`packGIDirection`). `giDirectionRatio` in `realtimeLighting.frag` adapts the light to normal maps and to the reflected direction with it.
- Direct light of punctual lights on visible surfaces comes from the lighting pass and the shadow pages, GI never adds it. The direct light of emissive meshes and of the environment does come from GI.
- While GI is on, the sky shows `World.Skycube` like the path tracer. Pixels and rays both use `giEnvironment`, which returns the colored ambient light if there is no texture.
- `RealtimeGIData` counts the frames in which nothing changed that the light depends on. The passes use the count as the weight of the new frame and as the seed, so the same change always gives the same image (with more than four lights only if the light trees have the same order). After `Realtime.GI.SettleFrames` of them `isRunning` returns false and nothing is recorded anymore. A new input of the light (a variable, a version) has to be added to `RealtimeGIData::Inputs`.
- `RealtimePipeline::prepare` asks for the acceleration structures in every frame while GI is on. The handle of the TLAS is only final when the passes are recorded, so fetch it there. It is null without objects.
- `realtime/gi/giResources.hlsl` lists the registers of all GI resources, from 71 on. `realtime/gi/giTracing.hlsl` has the rays and the random numbers, `realtime/gi/giLights.hlsl` the light that arrives directly from lights at a point.
- `sampleGIPunctualLights`, `sampleGIDirectionalLights` and `sampleGIEmitters` take a `GISurface`, pick one light each and trace one shadow ray. They need a light tree for the choice, see below.
- An emissive mesh is either sampled or found by rays, never both. `isSampledEmitter` decides that from the start of a ray (the hit before, not the pixel) and `emitterLimit`, the largest radius relative to the distance (`GI_EMITTER_LIMIT_CACHE` for the cells). A pass that samples emitters at a point has to ignore the emission of what its rays from there hit when it returns true, with the same limit.
- `GIEnvironmentStage` averages the environment to 16x16 directions once per texture. `giAveragedEnvironment` reads the result, so that rays that meet a sun by chance don't bring thousands of times the average light. `REFERENCE` uses the full map, `_DEBUG.GI.ReferenceEnvironment` switches it to the averaged one. Surfaces can get a few percent brighter or darker with it (+2.4 % on a floor below the studio map), because light moves within a field of 14 degrees.
- `GIDebugViewStage` draws the debug views of GI. `GIIndirect` shows the light value as `x / (1 + x)`, without tonemapping. `GICells` has a color per cell of the world cache, and red where a pixel has none.

The world cache (`WorldCacheStage`, `realtime/gi/worldCache.hlsl`) stores the light that arrives at small pieces of surface, for whatever rays hit. It only runs in modes for which `RealtimeGIData::usesWorldCache` returns true, otherwise its buffers have a single entry.

- A cell stands for the surfaces in a cube of the world that face one of six sides. The size of the cube is a power of two that follows from the distance to the camera and `Realtime.GI.Cache.CellScale`, so turning the camera changes nothing.
- `sampleWorldCache` only reads and works in every shader with `GI_CACHE_READ_ONLY`. `requestCacheCell` finds or creates a cell and asks for an update. Without a request a cell gets no new light, and it is removed after 120 frames, or 30 if the table is half full or its bucket nearly full.
- `directLight` is the light of punctual and directional lights, `indirectLight` everything else, also emissive meshes and the environment. Visible surfaces only take `indirectLight`, ray hits need both.
- What is asked for after `giGrantCells` belongs to the next frame, so pass `g_gi.frame + 1`. This frame number only counts the frames in which GI runs.
- `requestCacheCell` reads every place of a bucket once and creates a cell with a compare exchange. Reading the bucket again for a free place creates cells twice. Freed cells have to be cleared, because others can find a new cell before its creator has written to it. `_DEBUG.GI.LogStats` logs the cells, requests, updates and duplicates (always 0).
- At most `Realtime.GI.Cache.UpdateBudget` cells are updated per frame: new ones first, then by the age of their light. `realtime/priorityBuckets.hlsl` has the functions for this, which the shadow pages use too.
- Only the cells that pixels asked for create cells where their rays hit, of twice the size. For the others a hit without a cell counts as bright as the cell itself. Without that, outdoor scenes get too bright, because the rays that reach the sky would have too much weight.
- An average keeps 4 updates while something changes, otherwise an eighth of all updates since then. With a larger share, light that is gone fades much slower, because the cells give it to each other.
- The buffers are overwritten in place and have to be connected in a chain from `WORLDCACHE_STAGE_CONNECTION_UPDATED` over all passes that use them to `_REQUESTED`.

`RealtimeLightTree` (owned by `RealtimeGIData`, only updated while GI is on) has a binary tree of the point and spot lights, one of the emissive submeshes, and a list of the directional lights. `pickFromLightTree` (`realtime/gi/lightTree.hlsl`) walks down from the root and picks a child by its power and distance.

- The layout of the nodes follows from the number of lights alone, on the CPU and in the shader: a node is followed by the nodes of its first child, which has (n + 1) / 2 of the n lights.
- A tree is built again when lights were created or deleted, and after 60 updates. In between, moved and changed lights keep their order, and only the nodes are calculated again. Nothing is done in frames in which no light changed.
- It runs in jobs. From 2048 lights on, a tree is split into eight subtrees with a job each.
- A light with a weight of 0 can never be picked. Whatever makes the light of a point possible (range, `isSampledEmitter`) has to be the same or wider in `calculateLightNodeWeight`, otherwise light is missing.
- The spheres of emitters are calculated on the CPU like in `isSampledEmitter`, from the bounds of the submesh or of the pose slot.

### Realtime shading outputs and subsurface scattering

`realtimeLighting.frag` writes three targets (`realtime/shadingTargets.hlsl`): diffuse lighting without the albedo, everything else ("specular": specular, emission, sky, and the colors of the debug views it draws), and a packed info target with the albedo, the diffuse weight and a subsurface id (0, or instance index + 1). `LightingCompositeStage` combines them as `specular + albedo * diffuseWeight * diffuse` before tonemapping. A pass that works on diffuse lighting goes between the two, reads it without the albedo and writes it without the albedo.

`SubsurfaceScatteringStage` is such a pass: a horizontal and a vertical compute blur (`realtime/subsurfaceBlur.comp`) with the Burley profile integrated along the other axis, scaled per pixel and color channel by `burleyD` from `materials/diffusionProfile.hlsl`, which the path tracer uses too. It only writes pixels with a subsurface id, the composite takes the unscattered diffuse for the others, and samples from other instances are rejected. `Realtime.Subsurface.SampleCount` is the maximum, kernels that cover fewer pixels take fewer samples. Straight lighting edges match the full profile, but small bright spots get a faint cross because the profile is not separable. Light passing through thin parts only exists in the path tracer. `examples/load_subsurface_test_scene.py` is the test scene for both.

Storage textures that are not RGBA32F need `[[vk::image_format("...")]]` in HLSL, otherwise the Vulkan validation layer reports a format mismatch.

### Threading

- The submitting thread (the Qt main thread, holding the GIL) calls `render()`, `queueRenderPipeline`, `createRenderPipeline` and every registration API; the pipeline and registration calls assert the thread. `render()` waits for the render thread, swaps the pending frame queue into the render frame and wakes the render thread, which records and submits.
- Registration (variables, shader roots and definitions, pipeline types) waits for the render thread to go idle first, so the variable map and shader library are never changed while it runs. Calling a registration API from the render thread (e.g. from a pipeline's `initialize`) would deadlock.
- Only the submitting thread drops queue references, so a pipeline's final `Release()` never happens on the render thread.
- `Renderer::prepare()` and `Renderer::render()` are sync points: while either runs, no other thread may create, change, upload to or release anything that belongs to the renderer (dropping the last reference is a release), or request a readback. Renderer code relies on this, so don't add locks or special handling for calls that break it. Between the sync points, buffers, textures, meshes and materials can be created and changed on any thread, one thread per object; render objects, variables and the creation of lights and pose slots are limited to the thread that calls `render()`. `buildMeshlets` is allowed on any thread at any time.
- Debug builds assert these rules (`inc_private/Renderer/Shared/SyncPointCheck.h`). A new function that queues a change starts with `YAPT_RENDERER_CALL()`, or `YAPT_RENDERER_CALL_SUBMITTING_THREAD()` when it isn't safe on several threads. Work the renderer does on its own threads and that may make such calls (commit jobs, the render thread) is marked with `YAPT_RENDERER_INTERNAL_WORK()`. The assert only fires when the calls really overlap.
- `render()` writes the bindless descriptors of new buffers and textures before it starts the managers' commit jobs. The jobs may release buffers and textures, but must not create any.

## Coding conventions

- Everything lives in namespace `YAPT` (nested `YAPT::Gfx` inside the `Gfx` module).
- Indentation is **tabs**, brace style is **Allman** (opening brace on its own line).
- Types are `PascalCase`; functions and methods are `camelCase`; private/protected member variables are prefixed `m_` (e.g. `m_frameIndex`, `m_renderPipelineMngr`).
- Headers use `#pragma once`, except the per-module `CommonDefines.h` files which use classic `#ifndef YAPT_<MODULE>_COMMONDEFINES_H` include guards.
- `.inl` files are used for template/inline definitions split out of a header (e.g. `Camera.inl`, `Transform.inl`, `JobSystem.inl`).
- Use `Vector` (`Common/Vector.h`) instead of `std::vector`, also for locals and private members. The exception is what pybind11 converts: parameters and return values of bound functions, and members they store or return directly.
- Logging goes through the `YAPT_LOG_DEBUG/WARNING/ERROR/FATAL_ERROR(fmt, ...)` printf-style macros in `Common/Logger.h`, not `std::cout`/`printf` directly.
- CMake source lists (`HEADERS`/`SOURCE`) are maintained by hand per target and fed through `generateVSFilters()` (from `CMakeCommon.txt`) to mirror the folder layout as Visual Studio filters — new files must be added to the relevant `CMakeLists.txt` explicitly (no globbing), except shaders and Python scripts which are globbed for IDE visibility only.
- Python code (`pythonScripts/yapt/`) uses `snake_case` functions/methods and a leading-underscore convention for "private" instance attributes (e.g. `self._renderer`, `self._scene`), following typical PySide6/Qt-application style rather than the C++ side's conventions.
