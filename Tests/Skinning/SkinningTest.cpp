//Creates skinned meshes and pose slots, reads back what a shader sees through their mesh entries (vertices, previous positions, bounds and
//meshlets) and compares it with skinning on the CPU. The meshes the slots use have to stay undeformed.
//
//    SkinningTest.exe                      both backends
//    SkinningTest.exe --backend Vulkan     only one (DirectX12 or Vulkan)
//
//Exit code 0 when everything matched, 1 on wrong results or a failed start, 3 on a failed assert

#include <Renderer/Renderer.h>
#include <Renderer/Buffer.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/PoseSlotProxy.h>
#include <Renderer/Shared/RenderPipeline/RenderPipelineBase.h>
#include <Renderer/Shared/RenderPipeline/RenderStage.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/SceneGpuData.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/Utility/RenderResourcesPool.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Common/Vector.h>
#include <skinningTest/readMeshEntryTypes.h>
#include <meshletTypes.h>
#include <skinningTypes.h>

#include <windows.h>
#include <timeapi.h>
#include <crtdbg.h>
#include <cfloat>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <map>
#include <memory>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <thread>

namespace YAPT
{
	namespace
	{
		typedef glm::vec<3, double, glm::packed_highp> dvec3p;

		const char* const PIPELINE_TYPE_NAME = "SkinningTest";
		const char* const SHADER_ROOT = "shaders/SkinningTest";
		const double READBACK_TIMEOUT_IN_SECONDS = 60.0;
		const size_t OUTPUT_SIZE_IN_DWORDS = 16 * 1024 * 1024;
		const uint32_t MAX_REPORTED_FAILURES = 5; //per case
		const double DIRECTION_TOLERANCE = 1e-4;

		template<typename T>
		RCPtr<T> own(T* raw)
		{
			RCPtr<T> ptr(raw);
			if (raw != nullptr)
			{
				raw->Release();
			}
			return ptr;
		}

		//xorshift32, the same numbers on every run
		class Random
		{
		public:
			explicit Random(uint32_t seed)
				:m_state(seed * 2654435761u + 1u)
			{

			}

			uint32_t next()
			{
				m_state ^= m_state << 13;
				m_state ^= m_state >> 17;
				m_state ^= m_state << 5;
				return m_state;
			}

			float range(float min, float max) { return min + (max - min) * float(next() >> 8) / float(1 << 24); }

			vec3p direction()
			{
				vec3p v;
				do
				{
					v = vec3p(range(-1.f, 1.f), range(-1.f, 1.f), range(-1.f, 1.f));
				} while (glm::dot(v, v) < 0.01f || glm::dot(v, v) > 1.f);
				return glm::normalize(v);
			}

		private:
			uint32_t m_state;
		};

		enum class Meshlets
		{
			NONE,
			BUILT,
			ONE_PER_TRIANGLE
		};

		struct MeshParams
		{
			uint32_t gridWidth = 16; //vertices of each submesh
			uint32_t gridHeight = 12;
			uint32_t quadStep = 1; //only every nth quad gets triangles
			uint32_t submeshCount = 1;
			bool use16BitIndices = true;
			uint32_t influenceCount = 4; //1, 4 or 8
			bool normals = true;
			bool tangents = true;
			Meshlets meshlets = Meshlets::BUILT;
			size_t leadingBytes = 0; //in front of the vertices, influences and indices
			uint32_t jointCount = 8;
			uint32_t seed = 1;
		};

		struct TestVertex
		{
			vec3p position;
			vec3p normal;
			vec4p tangent;
			uint16_t joints[8];
			uint16_t weights[8];
		};

		struct TestSubmesh
		{
			size_t firstVertex;
			Vector<uint32_t> indices; //as uploaded, relative to firstVertex
			Vector<MeshletDefinition> meshlets; //one for the whole submesh without meshlets
			AABB bounds;
		};

		struct TestMesh
		{
			MeshParams params;
			std::shared_ptr<const Vector<TestVertex>> vertices; //a new one for every change
			Vector<TestSubmesh> submeshes;
			RCPtr<Mesh> mesh;
		};

		//what a slot was skinned from
		struct SkinningInput
		{
			Vector<mat3x4p> pose;
			Vector<std::shared_ptr<const Vector<TestVertex>>> vertices; //of every mesh
		};

		struct TestSlot
		{
			RCPtr<PoseSlot> slot;
			Vector<TestMesh*> meshes;
			Vector<mat3x4p> pose;
			AABB bounds;
			bool usesMeshBounds; //until the first pose
			bool isSkinnedNextFrame;
			uint32_t skinnedFrame;
			bool isSkinnedOnce; //so far, the previous positions are the same as the current ones then
			SkinningInput skinned; //by the last skinning
			SkinningInput skinnedBefore; //by the one before
		};

		enum class Mirrored
		{
			NONE,
			ALL,
			SOME //only for one influence, blending a mirrored joint with others flattens the mesh
		};

		//a mesh entry of a slot, or of one of the meshes it uses
		struct ReadEntry
		{
			const TestSlot* slot;
			size_t meshIndex;
			size_t submeshIndex;
			size_t entryInSlot;
			bool isSource;
			uint32_t outputOffset;
			uint32_t meshletCount;
			uint32_t triangleCount;
			uint32_t gpuEntry; //set on the render thread
		};

		//shared by the main thread and the stage. The main thread only touches it while no frame runs that has the pipeline queued
		struct TestContext
		{
			Vector<ReadEntry> entries;
			size_t outputDwordCount;
			BufferHandle readback;
			FenceHandle fence;
			bool boundsWereReset;
			bool hadSkinningWork;
			BufferHandle entryBuffer;
			std::map<std::string, double> timers; //milliseconds of the GPU timers while they are on
		};

		struct ReadMeshEntryPushConstants
		{
			uint32_t entry;
			uint32_t meshletCount;
			uint32_t triangleCount;
			uint32_t outputOffset;
		};

		class SkinningTestStage final : public RenderStage
		{
		public:
			explicit SkinningTestStage(TestContext* context)
				:m_context(context),
				m_node(nullptr),
				m_output(YAPT_NULL_HANDLE)
			{

			}

			virtual void initialize(const InitializeData& data) override
			{
				CRenderer* renderer = getRenderer();
				BindlessTextureManager* texMngr = renderer->getTextureManager();
				BindlessBufferManager* buffMngr = renderer->getBufferManager();
				ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
				{
					{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
					{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
				};
				m_pass.init(renderer, renderer->getShaderLibrary()->getShaderPipeline("skinningTestReadMeshEntry"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
				m_pass.createPipelineState();
				m_context->fence = InvalidFenceHandle;
			}

			virtual void createNodes() override
			{
				const RenderGraphNodeSlotDefinition slots[] = { RenderGraphBufferSlotDefinition(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE) };
				m_node = getGraph()->createComputeNode(countOf(slots), slots, [](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData)
					{
						static_cast<SkinningTestStage*>(usrData)->readEntries(execContext.cmdBuffer);
					}, this, "readMeshEntries");
				getGraph()->markSlotUsedAfterGraph(m_node, 0);
			}

			virtual void onRenderGraphCompiled(const RenderGraphLifetimeData& data) override
			{
				const size_t size = OUTPUT_SIZE_IN_DWORDS * sizeof(uint32_t);
				RenderGraphResourceId id = m_node->getRenderGraphResourceIdForSlot(0);
				ResourceUsage usage = getGraph()->getRenderGraphResourceDescription(id).resourceUsage | RESOURCE_USAGE_COPY_SOURCE;
				m_output = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(usage, size), "Skinning Test Output");
				getGraph()->setRenderGraphResourceBuffer(id, m_output);
				m_context->readback = data.renderGraphLifetimeResources->requestBuffer(BufferDesc(RESOURCE_USAGE_COPY_DESTINATION, size, MemoryType::CPU_MAPPABLE_READBACK), "Skinning Test Readback");
			}

			virtual JobHandle prepare(const PrepareData& data) override { return {}; }

			virtual JobHandle update(const UpdateData& data) override
			{
				freeFence();

				CRenderer* renderer = getRenderer();
				BindlessMeshManager* meshes = renderer->getSceneGpuData()->getMeshManager();
				for (ReadEntry& entry : m_context->entries)
				{
					PoseSlotId id = static_cast<PoseSlotProxy*>(entry.slot->slot.get())->getID();
					if (entry.isSource)
					{
						MeshIndex mesh = renderer->getPoseSlotManager().getPoseSlotInternal(id).getMesh(entry.meshIndex).mesh;
						entry.gpuEntry = uint32_t(meshes->getFirstEntryIndex(mesh, RenderObjectPose()) + entry.submeshIndex);
					}
					else
					{
						entry.gpuEntry = uint32_t(meshes->getRangesForPoseSlot(id).entries.offset + entry.entryInSlot);
					}
				}
				m_context->boundsWereReset = meshes->haveSlotMeshletBoundsBeenReset();
				m_context->hadSkinningWork = renderer->getSceneGpuData()->hasSkinningWork();
				m_context->entryBuffer = meshes->getBufferHandle();
				collectTimers();

				BufferViewDesc rawDesc;
				rawDesc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
				BufferViewHandle entryView = meshes->getBufferViewHandle();
				BufferViewHandle meshletView = meshes->getMeshletBufferViewHandle();
				BufferViewHandle outputView = Gfx::getBufferView(renderer->getGfxHandle(), m_output, rawDesc);
				DescriptorSetUpdate updates[] =
				{
					{7, 0, 1, DescriptorPtr(&entryView)},
					{26, 0, 1, DescriptorPtr(&meshletView)},
					{27, 0, 1, DescriptorPtr(&outputView)}
				};
				m_pass.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
				m_pass.setExternallyOwnedDescriptorSet(1, renderer->getTextureManager()->getTextureArrayDescSet());
				m_pass.setExternallyOwnedDescriptorSet(2, renderer->getBufferManager()->getBufferArrayDescSet());
				return {};
			}

			virtual void beforeExecute(const ExecuteData& data) override {}

			virtual void afterSubmit() override
			{
				BufferReadbackDefinition copy = { m_output, m_context->readback, { 0, 0, m_context->outputDwordCount * sizeof(uint32_t) } };
				ReadbackDefinitions defs = {};
				defs.bufferReadbackDefinitions = &copy;
				defs.bufferReadbackCount = 1;

				GfxApiHandle gfx = getRenderer()->getGfxHandle();
				m_context->fence = Gfx::acquireFence(gfx, FenceType::CPU_GPU_SYNC);
				Gfx::readback(gfx, defs, GpuDownloadStage::AFTER_RENDER, m_context->fence);
			}

			virtual void shutdown() override
			{
				freeFence();
				m_pass.deinit();
			}

			virtual RenderStageConnection getOutputConnection(size_t id) override { return {}; }
			virtual void setInputConnection(size_t id, const RenderStageConnection& connection) override {}

		private:

			void readEntries(CommandBufferHandle commandBuffer)
			{
				m_pass.bindForDispatch(commandBuffer);
				for (const ReadEntry& entry : m_context->entries)
				{
					ReadMeshEntryPushConstants constants = { entry.gpuEntry, entry.meshletCount, entry.triangleCount, entry.outputOffset };
					m_pass.pushConstants(commandBuffer, &constants, sizeof(constants));
					Gfx::dispatch(getRenderer()->getGfxHandle(), commandBuffer, DivRoundUp(1 + entry.meshletCount + entry.triangleCount, uint32_t(READ_MESH_ENTRY_GROUP_SIZE)), 1, 1);
				}
			}

			void collectTimers()
			{
				GpuTimerFrameResults results = {};
				if (!Gfx::getCompletedGpuTimers(getRenderer()->getGfxHandle(), results)) return;
				for (size_t i = 0; i < results.timerCount; ++i)
				{
					const GpuTimerResult& timer = results.timers[i];
					m_context->timers[timer.name] = double(timer.endTicks - timer.beginTicks) * results.nanosecondsPerTick / 1e6;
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
			ComputeNode* m_node;
			PostProcessComputePassUtility m_pass;
			BufferHandle m_output;
		};

		class SkinningTestPipeline final : public RenderPipelineBase
		{
		public:
			explicit SkinningTestPipeline(TestContext* context)
				:m_context(context)
			{

			}

		protected:
			virtual void createStages() override { addRenderStage(new SkinningTestStage(m_context)); }
			virtual void connectStages() override {}

		private:
			TestContext* m_context;
		};

		RenderPipeline* createTestPipeline(void* userData)
		{
			return new SkinningTestPipeline(static_cast<TestContext*>(userData));
		}

		struct SkinnedVertex
		{
			dvec3p position;
			dvec3p positionTolerance;
			dvec3p normal;
			dvec3p tangent;
			float bitangentSign;
		};

		//pose is null for the undeformed mesh
		SkinnedVertex skinOnCpu(const TestVertex& vertex, const MeshParams& params, const mat3x4p* pose)
		{
			const dvec3p position(vertex.position);
			const dvec3p normal(vertex.normal);
			const dvec3p tangent(vertex.tangent);
			SkinnedVertex result = {};
			if (pose == nullptr)
			{
				result.position = position;
				result.normal = params.normals ? normal : dvec3p(0.0);
				if (params.tangents)
				{
					result.tangent = tangent;
					result.bitangentSign = vertex.tangent.w;
				}
				return result;
			}

			double blended[3][4] = {};
			double magnitudes[3][4] = {};
			for (size_t i = 0; i < 8; ++i)
			{
				if (vertex.weights[i] == 0) continue;
				for (int row = 0; row < 3; ++row)
				{
					for (int column = 0; column < 4; ++column)
					{
						double value = double(pose[vertex.joints[i]].rows[row][column]) * vertex.weights[i] / 65535.0;
						blended[row][column] += value;
						magnitudes[row][column] += abs(value);
					}
				}
			}

			dvec3p rows[3];
			for (int row = 0; row < 3; ++row)
			{
				rows[row] = dvec3p(blended[row][0], blended[row][1], blended[row][2]);
				result.position[row] = glm::dot(rows[row], position) + blended[row][3];
				double magnitude = glm::dot(dvec3p(magnitudes[row][0], magnitudes[row][1], magnitudes[row][2]), glm::abs(position)) + magnitudes[row][3];
				result.positionTolerance[row] = magnitude * 16.0 * FLT_EPSILON;
			}

			const dvec3p cofactors[3] = { glm::cross(rows[1], rows[2]), glm::cross(rows[2], rows[0]), glm::cross(rows[0], rows[1]) };
			const double mirrored = glm::dot(rows[0], cofactors[0]) < 0.0 ? -1.0 : 1.0;
			if (params.normals)
			{
				result.normal = glm::normalize(dvec3p(glm::dot(cofactors[0], normal), glm::dot(cofactors[1], normal), glm::dot(cofactors[2], normal)) * mirrored);
			}
			if (params.tangents)
			{
				dvec3p t(glm::dot(rows[0], tangent), glm::dot(rows[1], tangent), glm::dot(rows[2], tangent));
				result.tangent = glm::normalize(t - result.normal * glm::dot(result.normal, t));
				result.bitangentSign = vertex.tangent.w * float(mirrored);
			}
			return result;
		}

		class SkinningTest
		{
		public:
			explicit SkinningTest(Renderer* renderer)
				:m_renderer(renderer),
				m_concreteRenderer(static_cast<CRenderer*>(renderer)),
				m_gfx(m_concreteRenderer->getGfxHandle()),
				m_context{},
				m_random(12345),
				m_frameCount(0),
				m_failureCount(0),
				m_checkedVertexCount(0),
				m_stopped(false)
			{

			}

			bool run()
			{
				if (!m_concreteRenderer->getShaderLibrary()->loadPipelineDefinitions("skinningTestPipelineDefinitions.json", SHADER_ROOT) ||
					!m_renderer->registerRenderPipelineType(PIPELINE_TYPE_NAME, createTestPipeline, &m_context))
				{
					printf("  failed to load the test's pipeline\n");
					return false;
				}
				m_pipeline = m_renderer->createRenderPipeline(PIPELINE_TYPE_NAME);
				m_renderer->prepare();
				setOption(RVARNAME_SKINNING_LOG_STATS, true);

				struct Case
				{
					const char* name;
					void (SkinningTest::* function)();
				};
				const Case cases[] =
				{
					{ "16 bit indices, four influences, tangents", &SkinningTest::testSixteenBitIndices },
					{ "32 bit indices, eight influences, no tangents", &SkinningTest::testEightInfluences },
					{ "positions only", &SkinningTest::testPositionsOnly },
					{ "submeshes with vertex and buffer offsets", &SkinningTest::testSubmeshes },
					{ "several meshes in a slot", &SkinningTest::testSeveralMeshes },
					{ "mirrored and scaled joints", &SkinningTest::testMirroredJoints },
					{ "slot without a pose", &SkinningTest::testUnposedSlot },
					{ "meshlets of one triangle, more than one dispatch", &SkinningTest::testManyMeshlets },
					{ "more vertices than fit into one page", &SkinningTest::testSeveralPages },
					{ "previous positions over several frames", &SkinningTest::testPreviousPositions },
					{ "mesh entry buffer grows while a slot is held", &SkinningTest::testGrowingEntryBuffer },
					{ "many slots, posed on several threads", &SkinningTest::testManySlots },
					{ "meshlet buffer grows while a slot exists", &SkinningTest::testGrowingMeshletBuffer },
					{ "mesh changes while slots use it", &SkinningTest::testModifiedMesh },
					{ "memory of a destroyed slot is used again", &SkinningTest::testReusedMemory },
					{ "invalid meshes are refused", &SkinningTest::testInvalidMeshes },
					{ "GPU timers, none without slots", &SkinningTest::testTimers },
				};
				uint32_t failedCases = 0;
				for (const Case& testCase : cases)
				{
					auto start = std::chrono::steady_clock::now();
					m_failureCount = 0;
					m_checkedVertexCount = 0;
					(this->*testCase.function)();
					releaseEverything();
					double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
					printf("  %-6s %s (%llu vertices, %.1f s)\n", m_failureCount == 0 ? "ok" : "FAILED", testCase.name, (unsigned long long)m_checkedVertexCount, seconds);
					fflush(stdout);
					failedCases += m_failureCount > 0 ? 1 : 0;
					if (m_stopped)
					{
						break;
					}
				}

				m_pipeline = nullptr;
				return failedCases == 0;
			}

		private:

			void testSixteenBitIndices()
			{
				TestMesh& mesh = createMesh({});
				TestSlot& slot = createSlot({ &mesh });
				setRandomPose(slot);
				check({ &slot }, true);
				//nothing changed, so it must not be skinned again
				check({ &slot }, true);
				setRandomPose(slot);
				setRandomPose(slot);
				check({ &slot }, true);
			}

			void testEightInfluences()
			{
				MeshParams params;
				params.gridWidth = 300;
				params.gridHeight = 250;
				params.use16BitIndices = false;
				params.influenceCount = 8;
				params.tangents = false;
				params.jointCount = 70;
				TestMesh& mesh = createMesh(params);
				TestSlot& slot = createSlot({ &mesh });
				setRandomPose(slot);
				check({ &slot }, true);
			}

			void testPositionsOnly()
			{
				MeshParams params;
				params.normals = false;
				params.tangents = false;
				TestMesh& mesh = createMesh(params);
				TestSlot& slot = createSlot({ &mesh });
				setRandomPose(slot);
				check({ &slot }, true);
			}

			void testSubmeshes()
			{
				Vector<TestSlot*> slots;
				for (Meshlets meshlets : { Meshlets::NONE, Meshlets::BUILT, Meshlets::ONE_PER_TRIANGLE })
				{
					for (bool use16BitIndices : { true, false })
					{
						MeshParams params;
						params.gridWidth = 23;
						params.gridHeight = 9;
						params.submeshCount = 5;
						params.use16BitIndices = use16BitIndices;
						params.influenceCount = use16BitIndices ? 4 : 8;
						params.meshlets = meshlets;
						params.leadingBytes = 160;
						params.seed = uint32_t(slots.size()) + 10;
						slots.push_back(&createSlot({ &createMesh(params) }));
						setRandomPose(*slots.back());
					}
				}
				check(slots, true);
			}

			void testSeveralMeshes()
			{
				MeshParams params[4];
				params[1].tangents = false;
				params[1].influenceCount = 8;
				params[1].use16BitIndices = false;
				params[2].submeshCount = 3;
				params[2].meshlets = Meshlets::NONE;
				params[3].gridWidth = 2;
				params[3].gridHeight = 2;
				Vector<TestMesh*> meshes;
				for (MeshParams& p : params)
				{
					p.seed = uint32_t(meshes.size()) + 20;
					meshes.push_back(&createMesh(p));
				}
				TestSlot& all = createSlot(meshes);
				TestSlot& some = createSlot({ meshes[2], meshes[0] });
				setRandomPose(all);
				setRandomPose(some);
				check({ &all, &some }, true);
				setRandomPose(some);
				check({ &all, &some }, true);
			}

			void testMirroredJoints()
			{
				TestMesh& blended = createMesh({});
				MeshParams params;
				params.influenceCount = 1;
				params.seed = 2;
				TestMesh& rigid = createMesh(params);
				TestSlot& allMirrored = createSlot({ &blended });
				TestSlot& someMirrored = createSlot({ &rigid });
				setRandomPose(allMirrored, Mirrored::ALL);
				setRandomPose(someMirrored, Mirrored::SOME);
				check({ &allMirrored, &someMirrored }, true);
			}

			void testUnposedSlot()
			{
				MeshParams params;
				params.seed = 3;
				TestMesh& mesh = createMesh({});
				TestMesh& other = createMesh(params);
				TestSlot& slot = createSlot({ &mesh, &other });
				check({ &slot }, true);
				setRandomPose(slot);
				check({ &slot }, true);
			}

			void testManyMeshlets()
			{
				MeshParams params;
				params.gridWidth = 200;
				params.gridHeight = 200;
				params.meshlets = Meshlets::ONE_PER_TRIANGLE;
				TestSlot& slot = createSlot({ &createMesh(params) });
				setRandomPose(slot);
				check({ &slot }, false);
			}

			void testSeveralPages()
			{
				MeshParams params;
				params.gridWidth = 1024;
				params.gridHeight = 1024;
				params.quadStep = 101;
				params.use16BitIndices = false;
				TestMesh& mesh = createMesh(params);
				params.seed = 2;
				params.gridWidth = 1300;
				params.gridHeight = 1300;
				TestMesh& largerThanAPage = createMesh(params);
				TestSlot& first = createSlot({ &mesh });
				TestSlot& second = createSlot({ &mesh });
				TestSlot& third = createSlot({ &largerThanAPage });
				TestSlot& small = createSlot({ &createMesh({}) });
				for (TestSlot* slot : { &first, &second, &third, &small })
				{
					setRandomPose(*slot);
				}
				check({ &first, &second, &third, &small }, false);
				if (getVertexRange(first).page == getVertexRange(second).page || getVertexRange(second).page == getVertexRange(third).page)
				{
					fail("the slots share a page");
				}
				setRandomPose(second);
				check({ &first, &second, &third, &small }, false);
			}

			void testPreviousPositions()
			{
				MeshParams params;
				params.submeshCount = 3;
				params.leadingBytes = 160;
				TestMesh& first = createMesh(params);
				params.seed = 2;
				params.influenceCount = 8;
				params.tangents = false;
				TestMesh& second = createMesh(params);
				TestSlot& moving = createSlot({ &first, &second });
				TestSlot& held = createSlot({ &second });
				setRandomPose(moving);
				setRandomPose(held);
				check({ &moving, &held }, true);
				setRandomPose(held);
				check({ &moving, &held }, true);

				for (size_t i = 0; i < 3; ++i)
				{
					setRandomPose(moving);
					check({ &moving, &held }, true);
				}
				//nobody reads these back
				for (size_t i = 0; i < 3; ++i)
				{
					setRandomPose(moving);
					renderFrame();
				}
				check({ &moving, &held }, true);

				//a slot in memory that a frame has just used
				held.slot = nullptr;
				renderFrame();
				TestSlot& created = createSlot({ &second });
				check({ &moving, &created }, true);
				setRandomPose(created);
				check({ &moving, &created }, true);
			}

			void testGrowingEntryBuffer()
			{
				MeshParams params;
				params.submeshCount = 2;
				TestSlot& posed = createSlot({ &createMesh(params) });
				TestSlot& unposed = createSlot({ &createMesh({}) });
				for (size_t i = 0; i < 2; ++i)
				{
					setRandomPose(posed);
					check({ &posed, &unposed }, true);
				}

				const BufferHandle entryBuffer = m_context.entryBuffer;
				params.gridWidth = 2;
				params.gridHeight = 2;
				params.meshlets = Meshlets::NONE;
				params.submeshCount = 32;
				for (size_t i = 0; i < 64 && !m_stopped; ++i)
				{
					for (size_t k = 0; k < 4; ++k)
					{
						createMesh(params);
					}
					check({ &posed, &unposed }, true);
					if (m_context.entryBuffer != entryBuffer)
					{
						setRandomPose(posed);
						check({ &posed, &unposed }, true);
						return;
					}
				}
				fail("the mesh entry buffer never grew");
			}

			void testManySlots()
			{
				const size_t meshCount = 100;
				const size_t slotCount = 660;
				Vector<TestMesh*> meshes;
				for (size_t i = 0; i < meshCount; ++i)
				{
					MeshParams params;
					params.gridWidth = 2;
					params.gridHeight = 2;
					params.meshlets = Meshlets::NONE;
					params.seed = uint32_t(i) + 100;
					meshes.push_back(&createMesh(params));
				}
				Vector<TestSlot*> slots;
				Vector<TestSlot*> checked;
				for (size_t i = 0; i < slotCount; ++i)
				{
					slots.push_back(&createSlot(meshes));
					if (i % 16 == 0 || i + 1 == slotCount)
					{
						checked.push_back(slots.back());
					}
				}
				setPosesOnThreads(slots);
				check(checked, false);

				//only some of them
				Vector<TestSlot*> updated;
				for (size_t i = 0; i < slots.size(); i += 8)
				{
					updated.push_back(slots[i]);
				}
				setPosesOnThreads(updated);
				check(checked, false);
			}

			void testGrowingMeshletBuffer()
			{
				MeshParams params;
				params.submeshCount = 2;
				TestSlot& posed = createSlot({ &createMesh(params) });
				TestSlot& unposed = createSlot({ &createMesh({}) });
				for (size_t i = 0; i < 2; ++i)
				{
					setRandomPose(posed);
					check({ &posed, &unposed }, true);
				}

				params.gridWidth = 400;
				params.gridHeight = 300;
				params.use16BitIndices = false;
				params.submeshCount = 1;
				params.meshlets = Meshlets::ONE_PER_TRIANGLE;
				for (size_t i = 0; i < 8 && !m_stopped; ++i)
				{
					createMesh(params);
					check({ &posed, &unposed }, true);
					if (m_context.boundsWereReset)
					{
						return;
					}
				}
				fail("the meshlet buffer was never written again");
			}

			void testModifiedMesh()
			{
				MeshParams params;
				params.submeshCount = 2;
				TestMesh& mesh = createMesh(params);
				params.seed = 2;
				TestMesh& other = createMesh(params);
				TestSlot& posed = createSlot({ &other, &mesh });
				TestSlot& unposed = createSlot({ &mesh });
				TestSlot& unrelated = createSlot({ &other });
				setRandomPose(posed);
				setRandomPose(unrelated);
				check({ &posed, &unposed, &unrelated }, true);

				//other vertices and more meshlets
				params.seed = 3;
				params.meshlets = Meshlets::ONE_PER_TRIANGLE;
				modifyMesh(mesh, params);
				check({ &posed, &unposed, &unrelated }, true);

				//together with a pose, and fewer meshlets
				params.seed = 4;
				params.meshlets = Meshlets::NONE;
				modifyMesh(mesh, params);
				setRandomPose(posed);
				check({ &posed, &unposed, &unrelated }, true);
			}

			void testReusedMemory()
			{
				TestMesh& mesh = createMesh({});
				TestSlot& first = createSlot({ &mesh });
				TestSlot& destroyed = createSlot({ &mesh });
				TestSlot& last = createSlot({ &mesh });
				for (TestSlot* slot : { &first, &destroyed, &last })
				{
					setRandomPose(*slot);
				}
				check({ &first, &destroyed, &last }, true);
				SkinnedVertexRange range = getVertexRange(destroyed);
				destroyed.slot = nullptr;
				check({ &first, &last }, true);

				TestSlot& created = createSlot({ &mesh });
				setRandomPose(created);
				check({ &first, &last, &created }, true);
				SkinnedVertexRange newRange = getVertexRange(created);
				if (newRange.page != range.page || newRange.offset != range.offset)
				{
					fail("the new slot starts at dword %u of page %u, the destroyed one at %u of page %u", newRange.offset, newRange.page, range.offset, range.page);
				}

				//created and destroyed before a frame saw it
				TestSlot& neverRendered = createSlot({ &mesh });
				setRandomPose(neverRendered);
				neverRendered.slot = nullptr;
				check({ &first, &last, &created }, true);
			}

			void testInvalidMeshes()
			{
				TestMesh& valid = createMesh({});
				Mesh* twice[] = { valid.mesh.get(), valid.mesh.get() };
				Attribute position = { ResourceFormat::RGB32_SFLOAT, AttributeSemantic(AttributeSemanticName::POSITION, 0), 0 };
				VertexBufferLayout layout = { &position, 1, 12 };
				RCPtr<Mesh> withoutJoints = own(m_renderer->createMesh(&layout, 1, 3, 1, true));
				Mesh* invalid[] = { withoutJoints.get() };
				if (own(m_renderer->createPoseSlot(twice, 2, 8)).get() != nullptr) fail("a slot was created that lists a mesh twice");
				if (own(m_renderer->createPoseSlot(invalid, 1, 8)).get() != nullptr) fail("a slot was created for a mesh without joints");
				if (own(m_renderer->createPoseSlot(twice, 0, 8)).get() != nullptr) fail("a slot was created without meshes");
				if (own(m_renderer->createPoseSlot(twice, 1, 0)).get() != nullptr) fail("a slot was created without joints");
			}

			void testTimers()
			{
				const char* const nodes[] = { "skinVertices", "updateSkinnedEntries", "updateSkinnedMeshlets", "skinnedForShaders", "skinnedForBuilds" };
				setOption(RVARNAME_PROFILING_GPU_TIMERS, true);
				renderWithTimers(nullptr);
				if (m_context.timers.count("readMeshEntries") == 0)
				{
					fail("no timer of the test's own pass");
				}
				for (const char* node : nodes)
				{
					if (m_context.timers.count(node) > 0) fail("%s ran without a slot", node);
				}

				MeshParams params;
				params.gridWidth = 1024;
				params.gridHeight = 1024;
				params.quadStep = 101;
				params.use16BitIndices = false;
				renderWithTimers(&createSlot({ &createMesh(params) }));
				for (const char* node : nodes)
				{
					if (m_context.timers.count(node) == 0) fail("no timer for %s", node);
				}
				printf("    %u vertices skinned in %.3f ms, entries %.3f ms, meshlets %.3f ms\n", params.gridWidth * params.gridHeight, m_context.timers[nodes[0]], m_context.timers[nodes[1]], m_context.timers[nodes[2]]);
				setOption(RVARNAME_PROFILING_GPU_TIMERS, false);
			}

			//enough frames to get the timers of the first ones, with a new pose in each
			void renderWithTimers(TestSlot* slot)
			{
				m_context.entries.clear();
				m_context.outputDwordCount = 1;
				m_context.timers.clear();
				for (size_t i = 0; i < m_concreteRenderer->getPipelineLength() + 3; ++i)
				{
					if (slot != nullptr)
					{
						setRandomPose(*slot);
					}
					m_renderer->queueRenderPipeline(m_pipeline.get(), {});
					renderFrame();
				}
				//the last frame with the pipeline is done after this
				renderFrame();
			}

			void setOption(const char* name, bool enabled)
			{
				m_renderer->getRendererConfiguration()->getRendererVariable(name)->as<RenderVariableOptions>()->set(enabled ? 1 : 0);
			}

			//------------------------------------------------------------------------------------------------------------------------------

			void generateVertices(TestMesh& mesh)
			{
				const MeshParams& params = mesh.params;
				Random random(params.seed);
				auto vertices = std::make_shared<Vector<TestVertex>>();
				vertices->reserve(size_t(params.gridWidth) * params.gridHeight * params.submeshCount);
				for (uint32_t submesh = 0; submesh < params.submeshCount; ++submesh)
				{
					for (uint32_t y = 0; y < params.gridHeight; ++y)
					{
						for (uint32_t x = 0; x < params.gridWidth; ++x)
						{
							TestVertex vertex;
							vertex.position = vec3p(4.f * x / params.gridWidth - 2.f, random.range(-0.1f, 0.1f) + submesh, 4.f * y / params.gridHeight - 2.f);
							vertex.normal = random.direction();
							vec3p tangent = random.direction();
							tangent = glm::normalize(glm::cross(vertex.normal, abs(glm::dot(vertex.normal, tangent)) < 0.9f ? tangent : vec3p(vertex.normal.y, vertex.normal.z, -vertex.normal.x)));
							vertex.tangent = vec4p(tangent, (random.next() & 0x100) != 0 ? 1.f : -1.f);
							setInfluences(vertex, params, random);
							vertices->push_back(vertex);
						}
					}
				}
				mesh.vertices = vertices;
			}

			void setInfluences(TestVertex& vertex, const MeshParams& params, Random& random)
			{
				float weights[8] = {};
				float sum = 0.f;
				for (uint32_t i = 0; i < params.influenceCount; ++i)
				{
					//some are left out
					weights[i] = i > 0 && random.next() % 4 == 0 ? 0.f : random.range(0.05f, 1.f);
					sum += weights[i];
				}
				uint32_t remaining = 65535;
				for (uint32_t i = 8; i-- > 0;)
				{
					uint32_t weight = i == 0 ? remaining : uint32_t(weights[i] / sum * 65535.f);
					remaining -= weight;
					vertex.weights[i] = uint16_t(weight);
					//the joint of an unused influence must not be read
					vertex.joints[i] = weight > 0 ? uint16_t((random.next() >> 4) % params.jointCount) : uint16_t(0xFFFF);
				}
			}

			void generateSubmeshes(TestMesh& mesh)
			{
				const MeshParams& params = mesh.params;
				const uint32_t vertexCount = params.gridWidth * params.gridHeight;
				mesh.submeshes.clear();
				for (uint32_t submeshIndex = 0; submeshIndex < params.submeshCount; ++submeshIndex)
				{
					TestSubmesh submesh;
					submesh.firstVertex = size_t(submeshIndex) * vertexCount;
					const uint32_t quadCount = (params.gridWidth - 1) * (params.gridHeight - 1);
					for (uint32_t quad = 0; quad < quadCount; quad += params.quadStep)
					{
						uint32_t a = quad / (params.gridWidth - 1) * params.gridWidth + quad % (params.gridWidth - 1);
						uint32_t c = a + params.gridWidth;
						for (uint32_t index : { a, c, a + 1, a + 1, c, c + 1 })
						{
							submesh.indices.push_back(index);
						}
					}
					submesh.bounds = getBounds(mesh, submesh, 0, submesh.indices.size());
					createMeshlets(mesh, submesh);
					mesh.submeshes.push_back(submesh);
				}
			}

			static AABB getBounds(const TestMesh& mesh, const TestSubmesh& submesh, size_t firstIndex, size_t indexCount)
			{
				AABB bounds = AABB::createEmpty();
				for (size_t i = firstIndex; i < firstIndex + indexCount; ++i)
				{
					bounds.encapsulate(vec3((*mesh.vertices)[submesh.firstVertex + submesh.indices[i]].position));
				}
				return bounds;
			}

			void createMeshlets(const TestMesh& mesh, TestSubmesh& submesh)
			{
				const size_t triangleCount = submesh.indices.size() / 3;
				if (mesh.params.meshlets == Meshlets::BUILT)
				{
					MeshletBuildInput input;
					input.indices = submesh.indices.data();
					input.indexCount = submesh.indices.size();
					input.positions = &(*mesh.vertices)[submesh.firstVertex].position;
					input.positionStrideInBytes = sizeof(TestVertex);
					input.vertexCount = size_t(mesh.params.gridWidth) * mesh.params.gridHeight;
					RCPtr<MeshletBuildResult> result = own(m_renderer->buildMeshlets(input));
					const uint32_t* indices = static_cast<const uint32_t*>(result->getIndices());
					submesh.indices.assign(indices, indices + result->getIndexCount());
					submesh.meshlets.assign(result->getMeshlets(), result->getMeshlets() + result->getMeshletCount());
					return;
				}

				const size_t trianglesPerMeshlet = mesh.params.meshlets == Meshlets::NONE ? triangleCount : 1;
				for (size_t firstTriangle = 0; firstTriangle < triangleCount; firstTriangle += trianglesPerMeshlet)
				{
					AABB bounds = getBounds(mesh, submesh, firstTriangle * 3, trianglesPerMeshlet * 3);
					MeshletDefinition meshlet = {};
					meshlet.boundsMin = vec3p(bounds.min);
					meshlet.boundsMax = vec3p(bounds.max);
					meshlet.firstIndex = uint32_t(firstTriangle * 3);
					meshlet.triangleCount = uint32_t(trianglesPerMeshlet);
					meshlet.sphereCenter = vec3p(bounds.center());
					meshlet.sphereRadius = bounds.radius();
					meshlet.coneAxis = vec3p(0.f, 1.f, 0.f);
					meshlet.coneCutoff = 1.f;
					submesh.meshlets.push_back(meshlet);
				}
			}

			RCPtr<Buffer> createBuffer(const char* name, const Vector<uint8_t>& data)
			{
				RCPtr<Buffer> buffer = own(m_renderer->createBuffer(name, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_VERTEX_BUFFER | RESOURCE_USAGE_INDEX_BUFFER | RESOURCE_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT, data.size()));
				buffer->upload(0, data.size(), data.data());
				return buffer;
			}

			template<typename T>
			static void append(Vector<uint8_t>& data, const T* values, size_t count)
			{
				const uint8_t* bytes = reinterpret_cast<const uint8_t*>(values);
				data.append(bytes, bytes + sizeof(T) * count);
			}

			//everything of the mesh but its layout and counts
			void setMeshData(TestMesh& mesh)
			{
				const MeshParams& params = mesh.params;
				generateVertices(mesh);
				generateSubmeshes(mesh);

				Vector<uint8_t> vertices(params.leadingBytes, uint8_t(0xAB));
				Vector<uint8_t> influences(params.leadingBytes, uint8_t(0xAB));
				for (const TestVertex& vertex : *mesh.vertices)
				{
					append(vertices, &vertex.position, 1);
					if (params.normals) append(vertices, &vertex.normal, 1);
					if (params.tangents) append(vertices, &vertex.tangent, 1);
					for (uint32_t i = 0; i < (params.influenceCount == 8 ? 2u : 1u); ++i)
					{
						append(influences, vertex.joints + i * 4, 4);
						append(influences, vertex.weights + i * 4, 4);
					}
				}
				Vector<uint8_t> indices(params.leadingBytes, uint8_t(0xAB));
				for (const TestSubmesh& submesh : mesh.submeshes)
				{
					for (uint32_t index : submesh.indices)
					{
						append(indices, reinterpret_cast<const uint8_t*>(&index), params.use16BitIndices ? 2 : 4);
					}
				}
				mesh.mesh->setVertexBuffer(0, createBuffer("Skinning Test Vertices", vertices).get(), params.leadingBytes);
				mesh.mesh->setVertexBuffer(1, createBuffer("Skinning Test Influences", influences).get(), params.leadingBytes);
				mesh.mesh->setIndexBuffer(createBuffer("Skinning Test Indices", indices).get(), params.leadingBytes);

				size_t indexOffset = 0;
				for (size_t i = 0; i < mesh.submeshes.size(); ++i)
				{
					const TestSubmesh& submesh = mesh.submeshes[i];
					SubmeshDefinition definition(indexOffset, submesh.indices.size(), submesh.firstVertex, vec3p(submesh.bounds.min), vec3p(submesh.bounds.max));
					if (params.meshlets != Meshlets::NONE)
					{
						definition.meshlets = submesh.meshlets.data();
						definition.meshletCount = submesh.meshlets.size();
					}
					mesh.mesh->setSubmesh(i, definition);
					indexOffset += submesh.indices.size();
				}
			}

			TestMesh& createMesh(const MeshParams& params)
			{
				Attribute vertexAttributes[3];
				uint32_t attributeCount = 0;
				uint32_t stride = 0;
				auto addAttribute = [&](AttributeSemanticName semantic, ResourceFormat format, uint32_t size)
				{
					vertexAttributes[attributeCount++] = { format, AttributeSemantic(semantic, 0), stride };
					stride += size;
				};
				addAttribute(AttributeSemanticName::POSITION, ResourceFormat::RGB32_SFLOAT, 12);
				if (params.normals) addAttribute(AttributeSemanticName::NORMAL, ResourceFormat::RGB32_SFLOAT, 12);
				if (params.tangents) addAttribute(AttributeSemanticName::TANGENT, ResourceFormat::RGBA32_SFLOAT, 16);

				Attribute influenceAttributes[] =
				{
					{ ResourceFormat::RGBA16_UINT, AttributeSemantic(AttributeSemanticName::JOINTS, 0), 0 },
					{ ResourceFormat::RGBA16_UNORM, AttributeSemantic(AttributeSemanticName::WEIGHTS, 0), 8 },
					{ ResourceFormat::RGBA16_UINT, AttributeSemantic(AttributeSemanticName::JOINTS, 1), 16 },
					{ ResourceFormat::RGBA16_UNORM, AttributeSemantic(AttributeSemanticName::WEIGHTS, 1), 24 },
				};
				const bool eightInfluences = params.influenceCount == 8;
				VertexBufferLayout layouts[] = { { vertexAttributes, attributeCount, stride }, { influenceAttributes, eightInfluences ? 4u : 2u, eightInfluences ? 32u : 16u } };

				m_meshes.push_back(std::make_unique<TestMesh>());
				TestMesh& mesh = *m_meshes.back();
				mesh.params = params;
				size_t vertexCount = size_t(params.gridWidth) * params.gridHeight * params.submeshCount;
				mesh.mesh = own(m_renderer->createMesh(layouts, countOf(layouts), vertexCount, params.submeshCount, params.use16BitIndices));
				setMeshData(mesh);
				return mesh;
			}

			void modifyMesh(TestMesh& mesh, const MeshParams& params)
			{
				mesh.params = params;
				setMeshData(mesh);
				for (const std::unique_ptr<TestSlot>& slot : m_slots)
				{
					if (std::find(slot->meshes.begin(), slot->meshes.end(), &mesh) != slot->meshes.end())
					{
						slot->isSkinnedNextFrame = true;
					}
				}
			}

			TestSlot& createSlot(const Vector<TestMesh*>& meshes)
			{
				Vector<Mesh*> meshPointers;
				size_t jointCount = 0;
				for (TestMesh* mesh : meshes)
				{
					meshPointers.push_back(mesh->mesh.get());
					jointCount = glm::max(jointCount, size_t(mesh->params.jointCount));
				}
				m_slots.push_back(std::make_unique<TestSlot>());
				TestSlot& slot = *m_slots.back();
				slot.slot = own(m_renderer->createPoseSlot(meshPointers.data(), meshPointers.size(), jointCount));
				slot.meshes = meshes;
				const mat3x4p identity = { { vec4p(1.f, 0.f, 0.f, 0.f), vec4p(0.f, 1.f, 0.f, 0.f), vec4p(0.f, 0.f, 1.f, 0.f) } };
				slot.pose.assign(jointCount, identity);
				slot.bounds = AABB::createEmpty();
				slot.usesMeshBounds = true;
				slot.isSkinnedNextFrame = true;
				slot.skinnedFrame = 0;
				slot.isSkinnedOnce = false;
				return slot;
			}

			static void setPose(TestSlot& slot, Mirrored mirrored, uint32_t seed)
			{
				Random random(seed);
				for (mat3x4p& joint : slot.pose)
				{
					mat3 rotation = glm::mat3_cast(glm::angleAxis(random.range(-1.f, 1.f), vec3(random.direction())));
					vec3 scale(random.range(0.6f, 1.6f), random.range(0.6f, 1.6f), random.range(0.6f, 1.6f));
					if (mirrored == Mirrored::ALL || (mirrored == Mirrored::SOME && (random.next() & 0x100) != 0))
					{
						scale.x = -scale.x;
					}
					for (int row = 0; row < 3; ++row)
					{
						joint.rows[row] = vec4p(rotation[0][row] * scale.x, rotation[1][row] * scale.y, rotation[2][row] * scale.z, random.range(-2.f, 2.f));
					}
				}
				//any bounds do, the renderer only passes them on
				slot.bounds = AABB(vec3(random.range(-20.f, -10.f)), vec3(random.range(10.f, 20.f)));
				slot.usesMeshBounds = false;
				slot.isSkinnedNextFrame = true;
				slot.slot->setPose(slot.pose.data(), slot.pose.size(), slot.bounds);
			}

			void setRandomPose(TestSlot& slot, Mirrored mirrored = Mirrored::NONE)
			{
				setPose(slot, mirrored, m_random.next());
			}

			void setPosesOnThreads(const Vector<TestSlot*>& slots)
			{
				const uint32_t seed = m_random.next();
				Vector<std::thread> threads;
				for (size_t threadIndex = 0; threadIndex < 4; ++threadIndex)
				{
					threads.emplace_back([&slots, seed, threadIndex]()
						{
							for (size_t i = threadIndex; i < slots.size(); i += 4)
							{
								setPose(*slots[i], Mirrored::NONE, seed + uint32_t(i));
							}
						});
				}
				for (std::thread& thread : threads)
				{
					thread.join();
				}
			}

			SkinnedVertexRange getVertexRange(const TestSlot& slot)
			{
				return m_concreteRenderer->getPoseSlotManager().getPoseSlotInternal(static_cast<PoseSlotProxy*>(slot.slot.get())->getID()).getVertexRange();
			}

			void releaseEverything()
			{
				m_slots.clear();
				m_meshes.clear();
				renderFrame();
				renderFrame();
			}

			//------------------------------------------------------------------------------------------------------------------------------

			//renders a frame with everything that changed and compares the slots in it
			void check(const Vector<TestSlot*>& slots, bool checkSourceMeshes)
			{
				if (m_stopped) return;

				m_context.entries.clear();
				m_context.outputDwordCount = 0;
				for (const TestSlot* slot : slots)
				{
					addEntries(*slot, false);
					if (checkSourceMeshes)
					{
						addEntries(*slot, true);
					}
				}
				if (m_context.outputDwordCount > OUTPUT_SIZE_IN_DWORDS)
				{
					fail("%zu dwords to read back, there is only space for %zu", m_context.outputDwordCount, OUTPUT_SIZE_IN_DWORDS);
					return;
				}

				const bool expectsSkinning = std::any_of(m_slots.begin(), m_slots.end(), [](const std::unique_ptr<TestSlot>& slot) { return slot->isSkinnedNextFrame && slot->slot.get() != nullptr; });
				m_renderer->queueRenderPipeline(m_pipeline.get(), {});
				renderFrame();
				if (!waitForReadback())
				{
					fail("the readback never finished");
					m_stopped = true;
					return;
				}

				if (m_context.hadSkinningWork != expectsSkinning)
				{
					fail("hasSkinningWork returned %s", expectsSkinning ? "false" : "true");
				}
				const uint32_t* output = static_cast<const uint32_t*>(Gfx::map(m_gfx, m_context.readback, 0, m_context.outputDwordCount * sizeof(uint32_t)));
				m_output.assign(output, output + m_context.outputDwordCount);
				Gfx::unmap(m_gfx, m_context.readback, 0, 0);
				for (const ReadEntry& entry : m_context.entries)
				{
					checkEntry(entry);
				}
			}

			void addEntries(const TestSlot& slot, bool isSource)
			{
				size_t entryInSlot = 0;
				for (size_t meshIndex = 0; meshIndex < slot.meshes.size(); ++meshIndex)
				{
					const TestMesh& mesh = *slot.meshes[meshIndex];
					for (size_t i = 0; i < mesh.submeshes.size(); ++i, ++entryInSlot)
					{
						ReadEntry entry = {};
						entry.slot = &slot;
						entry.meshIndex = meshIndex;
						entry.submeshIndex = i;
						entry.entryInSlot = entryInSlot;
						entry.isSource = isSource;
						entry.outputOffset = uint32_t(m_context.outputDwordCount);
						entry.meshletCount = uint32_t(mesh.submeshes[i].meshlets.size());
						entry.triangleCount = uint32_t(mesh.submeshes[i].indices.size() / 3);
						m_context.entries.push_back(entry);
						m_context.outputDwordCount += READ_ENTRY_SIZE_IN_DWORDS + size_t(entry.meshletCount) * READ_MESHLET_SIZE_IN_DWORDS + size_t(entry.triangleCount) * READ_TRIANGLE_SIZE_IN_DWORDS;
					}
				}
			}

			void checkEntry(const ReadEntry& entry)
			{
				const TestMesh& mesh = *entry.slot->meshes[entry.meshIndex];
				const TestSubmesh& submesh = mesh.submeshes[entry.submeshIndex];
				const uint32_t* output = m_output.data() + entry.outputOffset;

				AABB bounds = entry.isSource ? submesh.bounds : entry.slot->bounds;
				if (!entry.isSource && entry.slot->usesMeshBounds)
				{
					bounds = AABB::createEmpty();
					for (const TestMesh* slotMesh : entry.slot->meshes)
					{
						for (const TestSubmesh& slotSubmesh : slotMesh->submeshes)
						{
							bounds.encapsulate(slotSubmesh.bounds);
						}
					}
				}
				const uint32_t poseSlot = entry.isSource ? 0 : uint32_t(static_cast<PoseSlotProxy*>(entry.slot->slot.get())->getID()) + 1;
				const uint32_t skinnedFrame = entry.isSource ? 0xFFFFFFFF : entry.slot->skinnedFrame;
				if (output[0] != submesh.indices.size() || output[1] != submesh.meshlets.size()) failEntry(entry, "%u indices and %u meshlets instead of %zu and %zu", output[0], output[1], submesh.indices.size(), submesh.meshlets.size());
				if (output[2] != poseSlot) failEntry(entry, "pose slot %u instead of %u", output[2], poseSlot);
				if (output[3] != skinnedFrame) failEntry(entry, "skinned in frame %u instead of %u", output[3], skinnedFrame);
				if (!isEqual(output + 4, vec3p(bounds.min)) || !isEqual(output + 7, vec3p(bounds.max))) failEntry(entry, "wrong bounds");
				if (output[10] != (entry.isSource ? 0u : 1u)) failEntry(entry, "%s previous positions", entry.isSource ? "has" : "has no");

				const uint32_t* meshlets = output + READ_ENTRY_SIZE_IN_DWORDS;
				const uint32_t* triangles = meshlets + submesh.meshlets.size() * READ_MESHLET_SIZE_IN_DWORDS;
				checkVertices(entry, mesh, submesh, triangles);
				checkMeshlets(entry, submesh, bounds, meshlets, triangles);
			}

			void checkVertices(const ReadEntry& entry, const TestMesh& mesh, const TestSubmesh& submesh, const uint32_t* triangles)
			{
				size_t wrongPositions = 0;
				size_t wrongNormals = 0;
				size_t wrongTangents = 0;
				size_t wrongPreviousPositions = 0;
				const SkinningInput& before = entry.slot->skinnedBefore;
				for (size_t i = 0; i < submesh.indices.size(); ++i)
				{
					const size_t vertexIndex = submesh.firstVertex + submesh.indices[i];
					const SkinnedVertex expected = skinOnCpu((*mesh.vertices)[vertexIndex], mesh.params, entry.isSource ? nullptr : entry.slot->pose.data());
					const uint32_t* triangle = triangles + i / 3 * READ_TRIANGLE_SIZE_IN_DWORDS;
					const size_t corner = i % 3 * 3;
					const double tolerance = entry.isSource ? 0.0 : DIRECTION_TOLERANCE;
					wrongPositions += isNear(triangle + corner, expected.position, expected.positionTolerance) ? 0 : 1;
					wrongNormals += isNear(triangle + 9 + corner, expected.normal, dvec3p(tolerance)) ? 0 : 1;
					const uint32_t* tangent = triangle + 18 + i % 3 * 4;
					float bitangentSign;
					memcpy(&bitangentSign, tangent + 3, sizeof(float));
					wrongTangents += isNear(tangent, expected.tangent, dvec3p(tolerance)) && bitangentSign == expected.bitangentSign ? 0 : 1;
					if (entry.isSource) continue;

					const SkinnedVertex previous = skinOnCpu((*before.vertices[entry.meshIndex])[vertexIndex], mesh.params, before.pose.data());
					const bool isRight = entry.slot->isSkinnedOnce ? memcmp(triangle + 30 + corner, triangle + corner, sizeof(vec3p)) == 0 : isNear(triangle + 30 + corner, previous.position, previous.positionTolerance);
					wrongPreviousPositions += isRight ? 0 : 1;
				}
				m_checkedVertexCount += submesh.indices.size();
				if (wrongPositions + wrongNormals + wrongTangents + wrongPreviousPositions > 0)
				{
					failEntry(entry, "%zu wrong positions, %zu normals, %zu tangents and %zu previous positions of %zu", wrongPositions, wrongNormals, wrongTangents, wrongPreviousPositions, submesh.indices.size());
				}
			}

			//has to be the exact box around the vertices the shader sees. A meshlet that is too large for that gets the bounds of the entry
			void checkMeshlets(const ReadEntry& entry, const TestSubmesh& submesh, const AABB& entryBounds, const uint32_t* output, const uint32_t* triangles)
			{
				size_t wrongRanges = 0;
				size_t wrongBounds = 0;
				size_t usableCones = 0;
				for (size_t i = 0; i < submesh.meshlets.size(); ++i)
				{
					const MeshletDefinition& source = submesh.meshlets[i];
					MeshletDefinition meshlet;
					memcpy(&meshlet, output + i * READ_MESHLET_SIZE_IN_DWORDS, sizeof(meshlet));
					wrongRanges += meshlet.firstIndex == source.firstIndex && meshlet.triangleCount == source.triangleCount ? 0 : 1;
					if (entry.isSource)
					{
						wrongBounds += meshlet.boundsMin == source.boundsMin && meshlet.boundsMax == source.boundsMax && meshlet.sphereRadius >= 0.f ? 0 : 1;
						continue;
					}

					AABB bounds = entryBounds;
					if (source.triangleCount <= SKINNING_MESHLET_GROUP_SIZE * SKINNING_TRIANGLES_PER_THREAD && source.triangleCount <= MESHLET_MAX_TRIANGLES)
					{
						bounds = AABB::createEmpty();
						for (size_t k = source.firstIndex; k < source.firstIndex + size_t(source.triangleCount) * 3; ++k)
						{
							vec3p position;
							memcpy(&position, triangles + k / 3 * READ_TRIANGLE_SIZE_IN_DWORDS + k % 3 * 3, sizeof(position));
							bounds.encapsulate(vec3(position));
						}
					}
					wrongBounds += meshlet.boundsMin == vec3p(bounds.min) && meshlet.boundsMax == vec3p(bounds.max) ? 0 : 1;
					usableCones += meshlet.coneCutoff < 1.f ? 1 : 0;
				}
				if (wrongRanges + wrongBounds + usableCones > 0)
				{
					failEntry(entry, "%zu meshlets with wrong triangles, %zu with wrong bounds and %zu with a cone, of %zu", wrongRanges, wrongBounds, usableCones, submesh.meshlets.size());
				}
			}

			static bool isEqual(const uint32_t* output, const vec3p& expected)
			{
				vec3p value;
				memcpy(&value, output, sizeof(value));
				return value == expected;
			}

			static bool isNear(const uint32_t* output, const dvec3p& expected, const dvec3p& tolerance)
			{
				vec3p value;
				memcpy(&value, output, sizeof(value));
				//false for NaNs
				return glm::all(glm::lessThanEqual(glm::abs(dvec3p(value) - expected), tolerance));
			}

			template<typename... Args>
			void failEntry(const ReadEntry& entry, const char* format, Args... args)
			{
				char message[256];
				snprintf(message, sizeof(message), format, args...);
				size_t slotIndex = 0;
				while (m_slots[slotIndex].get() != entry.slot) ++slotIndex;
				fail("slot %zu, mesh %zu, submesh %zu%s: %s", slotIndex, entry.meshIndex, entry.submeshIndex, entry.isSource ? " (undeformed)" : "", message);
			}

			void fail(const char* format, ...)
			{
				++m_failureCount;
				if (m_failureCount > MAX_REPORTED_FAILURES) return;
				va_list args;
				va_start(args, format);
				printf("    ");
				vprintf(format, args);
				printf("\n");
				va_end(args);
				if (m_failureCount == MAX_REPORTED_FAILURES)
				{
					printf("    not listing any more failures of this case\n");
				}
				fflush(stdout);
			}

			//waits for the previous frame before starting the new one
			void renderFrame()
			{
				//the renderer counts its frames from 0 too
				for (const std::unique_ptr<TestSlot>& slot : m_slots)
				{
					if (slot->isSkinnedNextFrame)
					{
						SkinningInput input;
						input.pose = slot->pose;
						for (const TestMesh* mesh : slot->meshes)
						{
							input.vertices.push_back(mesh->vertices);
						}
						slot->isSkinnedOnce = slot->skinned.pose.empty();
						slot->skinnedBefore = slot->isSkinnedOnce ? input : slot->skinned;
						slot->skinned = input;
						slot->skinnedFrame = m_frameCount;
						slot->isSkinnedNextFrame = false;
					}
				}
				++m_frameCount;

				RenderParameters params;
				params.view = mat4(1.f);
				params.projection = mat4(1.f);
				params.nearFar = vec2(0.1f, 100.f);
				params.frameDeltaInSeconds = 1.f / 60.f;
				m_renderer->render(params);
				//what is created and uploaded from here on belongs to the next frame
				m_renderer->prepare();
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
			CRenderer* m_concreteRenderer;
			GfxApiHandle m_gfx;
			TestContext m_context;
			RCPtr<RenderPipeline> m_pipeline;
			Vector<std::unique_ptr<TestMesh>> m_meshes;
			Vector<std::unique_ptr<TestSlot>> m_slots;
			Vector<uint32_t> m_output;
			Random m_random;
			uint32_t m_frameCount;
			uint32_t m_failureCount;
			uint64_t m_checkedVertexCount;
			bool m_stopped;
		};

		//nothing is presented, but the Vulkan backend picks its device and formats with a surface
		HWND createHiddenWindow()
		{
			return CreateWindowExA(0, "STATIC", "SkinningTest", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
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
				SkinningTest test(renderer);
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
		printf("usage: SkinningTest [--backend DirectX12|Vulkan]\n");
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
