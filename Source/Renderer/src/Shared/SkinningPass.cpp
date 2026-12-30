#include <Renderer/Shared/SkinningPass.h>
#include <Renderer/Shared/BindlessBufferManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/BindlessTextureManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Renderer/Shared/SkinnedVertexMemory.h>
#include <Common/Logger.h>
#include <Common/Profiler.h>
#include <cullingTypes.h>
#include <meshletTypes.h>
#include <skinningTypes.h>
#include <algorithm>
#include <atomic>

namespace YAPT
{
	//keep these in sync with the shaders in skinning/
	struct SkinningJobGPU
	{
		uvec2p positionBuffer;
		uvec2p normalBuffer;
		uvec2p tangentBuffer;
		uvec2p influenceBuffer;
		uint32_t positionOutput;
		uint32_t normalOutput;
		uint32_t tangentOutput;
		uint32_t firstJointMatrix;
		uint32_t vertexCount;
		uint32_t flags;
		uint32_t previousPositionOutput;
		uint32_t pad;
	};
	static_assert(sizeof(SkinningJobGPU) == 64, "SkinningJobGPU must match the HLSL layout");

	struct SkinningChunkGPU
	{
		uint32_t job;
		uint32_t firstVertex;
	};

	struct SkinnedEntryGPU
	{
		vec3p boundsMin;
		uint32_t entry;
		vec3p boundsMax;
		uint32_t pad;
	};

	struct SkinnedMeshletGPU
	{
		uint32_t entry;
		uint32_t meshlet;
	};

	struct SkinVerticesPushConstants
	{
		uint32_t firstElement;
	};

	struct UpdateSkinnedEntriesPushConstants
	{
		uint32_t firstElement;
		uint32_t entryCount;
		uint32_t skinnedFrame;
	};

	struct UpdateSkinnedMeshletsPushConstants
	{
		uint32_t firstElement;
	};

	static_assert(sizeof(mat3x4p) == 48, "mat3x4p must match JointMatrixGPU");
	static_assert(sizeof(MeshEntryGPU) == MESH_ENTRY_SIZE_IN_BYTES && offsetof(MeshEntryGPU, boundsMin) == MESH_ENTRY_BOUNDS_MIN_OFFSET &&
		offsetof(MeshEntryGPU, skinnedFrame) == MESH_ENTRY_SKINNED_FRAME_OFFSET && offsetof(MeshEntryGPU, boundsMax) == MESH_ENTRY_BOUNDS_MAX_OFFSET, "updateSkinnedEntries.comp writes these");
	static_assert(sizeof(MeshletDefinition) == MESHLET_GPU_ENTRY_SIZE_IN_BYTES && offsetof(MeshletDefinition, boundsMin) == MESHLET_BOUNDS_MIN_OFFSET &&
		offsetof(MeshletDefinition, firstIndex) == MESHLET_FIRST_INDEX_OFFSET && offsetof(MeshletDefinition, boundsMax) == MESHLET_BOUNDS_MAX_OFFSET &&
		offsetof(MeshletDefinition, triangleCount) == MESHLET_TRIANGLE_COUNT_OFFSET, "updateSkinnedMeshlets.comp uses these");
	static_assert(SKINNING_MESHLET_GROUP_SIZE * SKINNING_TRIANGLES_PER_THREAD >= MESHLET_MAX_TRIANGLES, "a group has to cover a whole meshlet");

	static constexpr size_t MAX_JOBS = 8;
	static constexpr size_t MIN_SLOTS_PER_JOB = 16;
	static constexpr uint64_t STATS_INTERVAL_IN_FRAMES = 60;
	static constexpr ResourceUsage LIST_USAGE = RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER;

	//hull, domain and geometry shaders are not used anywhere, and need device features on Vulkan
	static constexpr ShaderStages READING_STAGES = SHADERSTAGE_VERTEX | SHADERSTAGE_FRAGMENT | SHADERSTAGE_COMPUTE | SHADERSTAGE_RT_RAYGENERATION | SHADERSTAGE_RT_MISS |
		SHADERSTAGE_RT_ANY_HIT | SHADERSTAGE_RT_CLOSEST_HIT | SHADERSTAGE_RT_INTERSECTION;

	static BufferViewHandle getRawView(GfxApiHandle gfx, BufferHandle buffer)
	{
		BufferViewDesc desc;
		desc.flags = BufferViewFlagBits::BUFFERVIEWFLAGS_RAW;
		return Gfx::getBufferView(gfx, buffer, desc);
	}

	SkinningPass::SkinningPass(CRenderer* renderer)
		:m_renderer(renderer),
		m_gfx(renderer->getGfxHandle()),
		m_graph(nullptr),
		m_pagesResource{},
		m_entriesResource{},
		m_meshletsResource{},
		m_jobs(LIST_USAGE, false, false),
		m_chunks(LIST_USAGE, false, false),
		m_skinnedEntries(LIST_USAGE, false, false),
		m_skinnedMeshlets(LIST_USAGE, false, false),
		m_jointMatrices(LIST_USAGE, false, false),
		m_counts{},
		m_skinnedFrame(0),
		m_isRecorded(false),
		m_skinnedVertexCount(0),
		m_boundsResetCount(0),
		m_lastStatsFrame(0)
	{
		m_logStatsVar = renderer->getConcreteRendererConfiguration().getOptionsVariable(RVARNAME_SKINNING_LOG_STATS);
		m_jobs.init(m_gfx);
		m_chunks.init(m_gfx);
		m_skinnedEntries.init(m_gfx);
		m_skinnedMeshlets.init(m_gfx);
		m_jointMatrices.init(m_gfx);
	}

	SkinningPass::~SkinningPass()
	{
		if (m_graph != nullptr)
		{
			Gfx::destroyRenderGraph(m_gfx, m_graph);
		}
	}

	void SkinningPass::initialize()
	{
		BindlessTextureManager* texMngr = m_renderer->getTextureManager();
		BindlessBufferManager* buffMngr = m_renderer->getBufferManager();
		ExplicitDescriptorSetDefinition explicitDescSetDefs[] =
		{
			{1, &texMngr->getBindingDefinition(), 1, texMngr->getLayout()},
			{2, &buffMngr->getBindingDefinition(), 1, buffMngr->getLayout()}
		};
		ShaderLibrary* shaders = m_renderer->getShaderLibrary();
		m_skinVertices.init(m_renderer, shaders->getShaderPipeline("skinVertices"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_skinVertices.createPipelineState();
		m_updateEntries.init(m_renderer, shaders->getShaderPipeline("updateSkinnedEntries"));
		m_updateEntries.createPipelineState();
		m_updateMeshlets.init(m_renderer, shaders->getShaderPipeline("updateSkinnedMeshlets"), nullptr, 0, explicitDescSetDefs, countOf(explicitDescSetDefs));
		m_updateMeshlets.createPipelineState();

		const RenderGraphBufferSlotDefinition write(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ_WRITE, SHADERSTAGE_COMPUTE);
		const RenderGraphBufferSlotDefinition read(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, SHADERSTAGE_COMPUTE);
		const RenderGraphBufferSlotDefinition readByShaders(RESOURCE_USAGE_STORAGE_BUFFER, ACCESS_FLAGS_READ, READING_STAGES);
		const RenderGraphBufferSlotDefinition readByBuilds(RESOURCE_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT, ACCESS_FLAGS_READ, SHADERSTAGE_NONE);

		m_graph = Gfx::createRenderGraph(m_gfx);
		const RenderGraphNodeSlotDefinition skinSlots[] = { write };
		ComputeNode* skinVertices = m_graph->createComputeNode(countOf(skinSlots), skinSlots,
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<SkinningPass*>(usrData)->executeSkinVertices(execContext.cmdBuffer); }, this, "skinVertices");

		const RenderGraphNodeSlotDefinition entrySlots[] = { write };
		ComputeNode* updateEntries = m_graph->createComputeNode(countOf(entrySlots), entrySlots,
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<SkinningPass*>(usrData)->executeUpdateEntries(execContext.cmdBuffer); }, this, "updateSkinnedEntries");

		enum Slots
		{
			SLOT_PAGES,
			SLOT_ENTRIES,
			SLOT_MESHLETS
		};
		const RenderGraphNodeSlotDefinition meshletSlots[] = { read, read, write };
		ComputeNode* updateMeshlets = m_graph->createComputeNode(countOf(meshletSlots), meshletSlots,
			[](RenderGraphNode* node, const RenderGraphNodeExecutionContext& execContext, void* usrData) { static_cast<SkinningPass*>(usrData)->executeUpdateMeshlets(execContext.cmdBuffer); }, this, "updateSkinnedMeshlets");

		//no work, only the barriers in front of them
		const RenderGraphNodeSlotDefinition shaderSlots[] = { readByShaders, readByShaders, readByShaders };
		GenericExecuteNode* forShaders = m_graph->createGenericExecuteNode(countOf(shaderSlots), shaderSlots, nullptr, nullptr, "skinnedForShaders");
		const RenderGraphNodeSlotDefinition buildSlots[] = { readByBuilds };
		GenericExecuteNode* forBuilds = m_graph->createGenericExecuteNode(countOf(buildSlots), buildSlots, nullptr, nullptr, "skinnedForBuilds");

		//every reader gets its edge from the node that wrote, on Vulkan a barrier waits for the node its edge comes from
		m_graph->createEdge(skinVertices, 0, updateMeshlets, SLOT_PAGES);
		m_graph->createEdge(skinVertices, 0, forShaders, SLOT_PAGES);
		m_graph->createEdge(skinVertices, 0, forBuilds, 0);
		m_graph->createEdge(updateEntries, 0, updateMeshlets, SLOT_ENTRIES);
		m_graph->createEdge(updateEntries, 0, forShaders, SLOT_ENTRIES);
		m_graph->createEdge(updateMeshlets, SLOT_MESHLETS, forShaders, SLOT_MESHLETS);

		m_graph->compile();
		m_graph->setupScheduling(1);
		m_pagesResource = skinVertices->getRenderGraphResourceIdForSlot(0);
		m_entriesResource = updateEntries->getRenderGraphResourceIdForSlot(0);
		m_meshletsResource = updateMeshlets->getRenderGraphResourceIdForSlot(SLOT_MESHLETS);
	}

	void SkinningPass::addSlot(const BindlessMeshManager& meshes, PoseSlotId id, bool isSkinned)
	{
		const PoseSlotInternal& slot = m_renderer->getPoseSlotManager().getPoseSlotInternal(id);
		const BindlessMeshManager::OwnerRanges& ranges = meshes.getRangesForPoseSlot(id);
		m_slots.push_back({ id, isSkinned, m_counts.jobs, m_counts.chunks, m_counts.entries, m_counts.meshlets, m_counts.jointMatrices });
		m_counts.meshlets += uint32_t(ranges.meshlets.count);
		if (!isSkinned) return;

		uint32_t chunkCount = 0;
		for (size_t i = 0; i < slot.getMeshCount(); ++i)
		{
			uint32_t vertexCount = slot.getMesh(i).vertexCount;
			chunkCount += (vertexCount + SKINNING_CHUNK_SIZE - 1) / SKINNING_CHUNK_SIZE;
			m_skinnedVertexCount += vertexCount;
		}

		uint32_t page = slot.getVertexRange().page;
		if (m_pageChunks.empty() || m_pageChunks.back().page != page)
		{
			m_pageChunks.push_back({ page, m_counts.chunks, 0 });
		}
		m_pageChunks.back().chunkCount += chunkCount;

		m_counts.jobs += uint32_t(slot.getMeshCount());
		m_counts.chunks += chunkCount;
		m_counts.entries += uint32_t(ranges.entries.count);
		m_counts.jointMatrices += uint32_t(slot.getJointCount());
	}

	void SkinningPass::gatherSlots(const BindlessMeshManager& meshes)
	{
		const PoseSlotManager& slotManager = m_renderer->getPoseSlotManager();
		Vector<PoseSlotId> updated = slotManager.getUpdatedEntries();
		std::sort(updated.begin(), updated.end(), [&](PoseSlotId a, PoseSlotId b)
			{
				return slotManager.getPoseSlotInternal(a).getVertexRange().page < slotManager.getPoseSlotInternal(b).getVertexRange().page;
			});
		for (PoseSlotId id : updated)
		{
			addSlot(meshes, id, true);
		}

		if (!meshes.haveSlotMeshletBoundsBeenReset()) return;

		Vector<bool> isUpdated(slotManager.getHighestAllocatedIndex() + 1, false);
		for (PoseSlotId id : updated)
		{
			isUpdated[id] = true;
		}
		auto iter = slotManager.getPoseSlotIterator();
		for (const PoseSlotInternal* slot = iter.getCurrent(); slot != nullptr; slot = iter.getNextValidEntry())
		{
			if (!isUpdated[slot->getID()])
			{
				addSlot(meshes, slot->getID(), false);
			}
		}
		m_boundsResetCount += m_slots.empty() ? 0 : 1;
	}

	void SkinningPass::writeSlot(const BindlessMeshManager& meshes, const SlotLists& lists, const MappedLists& mapped) const
	{
		const PoseSlotInternal& slot = m_renderer->getPoseSlotManager().getPoseSlotInternal(lists.slot);
		const BindlessMeshManager::OwnerRanges& ranges = meshes.getRangesForPoseSlot(lists.slot);

		if (lists.isSkinned)
		{
			memcpy(mapped.jointMatrices + lists.firstJointMatrix, slot.getJointMatrices(), slot.getJointCount() * sizeof(mat3x4p));
			for (uint32_t i = 0; i < ranges.entries.count; ++i)
			{
				SkinnedEntryGPU entry = {};
				entry.boundsMin = vec3p(slot.getBounds().min);
				entry.entry = uint32_t(ranges.entries.offset) + i;
				entry.boundsMax = vec3p(slot.getBounds().max);
				memcpy(mapped.entries + lists.firstEntry + i, &entry, sizeof(entry));
			}
		}

		uint32_t job = lists.firstJob;
		uint32_t chunk = lists.firstChunk;
		uint32_t entry = uint32_t(ranges.entries.offset);
		uint32_t meshlet = uint32_t(ranges.meshlets.offset);
		SkinnedMeshletGPU* meshletsOut = mapped.meshlets + lists.firstMeshlet;
		for (size_t meshIndex = 0; meshIndex < slot.getMeshCount(); ++meshIndex)
		{
			const PoseSlotMesh& slotMesh = slot.getMesh(meshIndex);
			const MeshInternal& mesh = *m_renderer->getMeshManager().getMeshInternal(slotMesh.mesh);
			for (size_t i = 0; i < mesh.getSubmeshCount(); ++i, ++entry)
			{
				size_t meshletCount = mesh.getSubmeshMeshletCount(i);
				for (size_t k = 0; k < meshletCount; ++k)
				{
					*meshletsOut++ = { entry, meshlet++ };
				}
			}
			if (!lists.isSkinned) continue;

			const MeshLayoutInfo& layout = mesh.getLayoutInfo();
			SkinningJobGPU gpuJob = {};
			gpuJob.positionBuffer = packVertexStream(mesh, layout.position0, 0);
			gpuJob.normalBuffer = packVertexStream(mesh, layout.normal0, 0);
			gpuJob.tangentBuffer = packVertexStream(mesh, layout.tangent0, 0);
			gpuJob.influenceBuffer = packVertexStream(mesh, layout.joints0, 0);
			gpuJob.positionOutput = slotMesh.positionOffset;
			gpuJob.normalOutput = slotMesh.normalOffset;
			gpuJob.tangentOutput = slotMesh.tangentOffset;
			gpuJob.firstJointMatrix = lists.firstJointMatrix;
			gpuJob.vertexCount = slotMesh.vertexCount;
			gpuJob.flags = (layout.joints1.isValid() ? SKINNING_JOB_FLAG_EIGHT_INFLUENCES : 0u) | (layout.normal0.isValid() ? SKINNING_JOB_FLAG_NORMALS : 0u) |
				(layout.tangent0.isValid() ? SKINNING_JOB_FLAG_TANGENTS : 0u) | (slot.isFirstSkinning() ? SKINNING_JOB_FLAG_FIRST_SKINNING : 0u);
			gpuJob.previousPositionOutput = slotMesh.previousPositionOffset;
			memcpy(mapped.jobs + job, &gpuJob, sizeof(gpuJob));

			for (uint32_t firstVertex = 0; firstVertex < slotMesh.vertexCount; firstVertex += SKINNING_CHUNK_SIZE)
			{
				mapped.chunks[chunk++] = { job, firstVertex };
			}
			++job;
		}
	}

	template<typename T>
	static T* mapList(DynamicSizeGpuBufferHelper<T>& buffer, uint32_t count, const char* name)
	{
		if (buffer.getAllocatedEntryCount() < std::max(count, 1u))
		{
			buffer.allocate(std::max(size_t(count) + 1, buffer.getAllocatedEntryCount() * 2), name);
		}
		return count > 0 ? reinterpret_cast<T*>(buffer.map(0, count)) : nullptr;
	}

	void SkinningPass::uploadLists(const BindlessMeshManager& meshes)
	{
		struct WriteJob
		{
			const SkinningPass* pass;
			const BindlessMeshManager* meshes;
			MappedLists mapped;
			std::atomic<size_t> next;
		};
		WriteJob writeJob;
		writeJob.pass = this;
		writeJob.meshes = &meshes;
		writeJob.mapped.jobs = mapList(m_jobs, m_counts.jobs, "Skinning Jobs");
		writeJob.mapped.chunks = mapList(m_chunks, m_counts.chunks, "Skinning Chunks");
		writeJob.mapped.entries = mapList(m_skinnedEntries, m_counts.entries, "Skinned Entries");
		writeJob.mapped.meshlets = mapList(m_skinnedMeshlets, m_counts.meshlets, "Skinned Meshlets");
		writeJob.mapped.jointMatrices = mapList(m_jointMatrices, m_counts.jointMatrices, "Joint Matrices");
		writeJob.next = 0;

		JobFunc writeSlots = [](void* userData)
		{
			WriteJob* job = static_cast<WriteJob*>(userData);
			for (size_t i = job->next.fetch_add(1); i < job->pass->m_slots.size(); i = job->next.fetch_add(1))
			{
				job->pass->writeSlot(*job->meshes, job->pass->m_slots[i], job->mapped);
			}
		};
		size_t jobCount = std::min(m_slots.size() / MIN_SLOTS_PER_JOB, MAX_JOBS);
		if (jobCount < 2)
		{
			writeSlots(&writeJob);
		}
		else
		{
			JobSystem& jobSystem = m_renderer->getJobSystem();
			JobHandle handles[MAX_JOBS];
			for (size_t i = 0; i < jobCount; ++i)
			{
				handles[i] = jobSystem.submit(writeSlots, &writeJob);
			}
			jobSystem.wait(jobSystem.combineDependencies(handles, jobCount));
		}

		if (m_counts.jobs > 0)
		{
			m_jobs.unmap();
			m_chunks.unmap();
			m_skinnedEntries.unmap();
			m_jointMatrices.unmap();
		}
		if (m_counts.meshlets > 0)
		{
			m_skinnedMeshlets.unmap();
		}
	}

	void SkinningPass::updateDescriptors(const BindlessMeshManager& meshes)
	{
		DescriptorSetHandle textures = m_renderer->getTextureManager()->getTextureArrayDescSet();
		DescriptorSetHandle buffers = m_renderer->getBufferManager()->getBufferArrayDescSet();
		m_skinVertices.setExternallyOwnedDescriptorSet(1, textures);
		m_skinVertices.setExternallyOwnedDescriptorSet(2, buffers);
		m_updateMeshlets.setExternallyOwnedDescriptorSet(1, textures);
		m_updateMeshlets.setExternallyOwnedDescriptorSet(2, buffers);

		{
			BufferViewHandle list = m_skinnedEntries.getBufferViewHandle();
			BufferViewHandle entries = getRawView(m_gfx, meshes.getBufferHandle());
			DescriptorSetUpdate updates[] =
			{
				{0, 0, 1, DescriptorPtr(&list)},
				{1, 0, 1, DescriptorPtr(&entries)}
			};
			m_updateEntries.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
		{
			BufferViewHandle entries = meshes.getBufferViewHandle();
			BufferViewHandle list = m_skinnedMeshlets.getBufferViewHandle();
			BufferViewHandle meshlets = getRawView(m_gfx, meshes.getMeshletBufferHandle());
			DescriptorSetUpdate updates[] =
			{
				{7, 0, 1, DescriptorPtr(&entries)},
				{26, 0, 1, DescriptorPtr(&list)},
				{27, 0, 1, DescriptorPtr(&meshlets)}
			};
			m_updateMeshlets.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));
		}
	}

	void SkinningPass::update(const BindlessMeshManager& meshes)
	{
		YAPT_PROFILE_FUNCTION();
		m_slots.clear();
		m_pageChunks.clear();
		m_counts = {};
		m_skinnedVertexCount = 0;
		m_skinnedFrame = uint32_t(m_renderer->getFrameIndex());

		if (m_renderer->getPoseSlotManager().getActiveEntriesCount() > 0)
		{
			gatherSlots(meshes);
		}
		if (!m_slots.empty())
		{
			if (m_graph == nullptr)
			{
				initialize();
			}
			uploadLists(meshes);
			updateDescriptors(meshes);
		}
		logStats();
	}

	bool SkinningPass::hasSkinningWork() const
	{
		return m_counts.jobs > 0;
	}

	CommandBufferHandle SkinningPass::record(const BindlessMeshManager& meshes)
	{
		if (m_slots.empty()) return YAPT_NULL_HANDLE;

		Vector<BufferHandle> pages;
		for (BufferHandle page : m_renderer->getPoseSlotManager().getVertexMemory().getCommittedPages())
		{
			if (page != YAPT_NULL_HANDLE)
			{
				pages.push_back(page);
			}
		}
		m_graph->setRenderGraphResourceBuffers(m_pagesResource, pages.data(), pages.size());
		m_graph->setRenderGraphResourceBuffer(m_entriesResource, meshes.getBufferHandle());
		m_graph->setRenderGraphResourceBuffer(m_meshletsResource, meshes.getMeshletBufferHandle());

		m_graph->prepareExecution(&m_renderer->getJobSystem());
		const CommandBufferHandle* commandBuffers = nullptr;
		size_t commandBufferCount = 0;
		m_graph->recordCommandBuffers(commandBuffers, commandBufferCount);
		assert(commandBufferCount == 1);
		m_isRecorded = true;
		return commandBuffers[0];
	}

	void SkinningPass::afterSubmit()
	{
		if (m_isRecorded)
		{
			m_graph->afterSubmit();
			m_isRecorded = false;
		}
	}

	//in several dispatches when one is not enough. Each starts at constants.firstElement
	template<typename PushConstants>
	static void dispatchElements(GfxApiHandle gfx, PostProcessComputePassUtility& pass, CommandBufferHandle commandBuffer, PushConstants constants, uint32_t elementCount, uint32_t elementsPerGroup)
	{
		pass.bindForDispatch(commandBuffer);
		while (elementCount > 0)
		{
			uint32_t dispatched = std::min(elementCount, CULL_MAX_DISPATCH_GROUPS * elementsPerGroup);
			pass.pushConstants(commandBuffer, &constants, sizeof(constants));
			Gfx::dispatch(gfx, commandBuffer, DivRoundUp(dispatched, elementsPerGroup), 1, 1);
			constants.firstElement += dispatched;
			elementCount -= dispatched;
		}
	}

	void SkinningPass::executeSkinVertices(CommandBufferHandle commandBuffer)
	{
		const Vector<BufferHandle>& pages = m_renderer->getPoseSlotManager().getVertexMemory().getCommittedPages();
		for (const PageChunks& chunks : m_pageChunks)
		{
			BufferViewHandle jobList = m_jobs.getBufferViewHandle();
			BufferViewHandle chunkList = m_chunks.getBufferViewHandle();
			BufferViewHandle jointMatrices = m_jointMatrices.getBufferViewHandle();
			BufferViewHandle page = getRawView(m_gfx, pages[chunks.page]);
			DescriptorSetUpdate updates[] =
			{
				{26, 0, 1, DescriptorPtr(&jobList)},
				{27, 0, 1, DescriptorPtr(&chunkList)},
				{28, 0, 1, DescriptorPtr(&jointMatrices)},
				{29, 0, 1, DescriptorPtr(&page)}
			};
			m_skinVertices.reserveAndUpdateDescriptorSet(0, updates, countOf(updates));

			dispatchElements(m_gfx, m_skinVertices, commandBuffer, SkinVerticesPushConstants{ chunks.firstChunk }, chunks.chunkCount, 1);
		}
	}

	void SkinningPass::executeUpdateEntries(CommandBufferHandle commandBuffer)
	{
		UpdateSkinnedEntriesPushConstants constants = { 0, m_counts.entries, m_skinnedFrame };
		dispatchElements(m_gfx, m_updateEntries, commandBuffer, constants, m_counts.entries, SKINNING_ENTRY_GROUP_SIZE);
	}

	void SkinningPass::executeUpdateMeshlets(CommandBufferHandle commandBuffer)
	{
		dispatchElements(m_gfx, m_updateMeshlets, commandBuffer, UpdateSkinnedMeshletsPushConstants{ 0 }, m_counts.meshlets, 1);
	}

	void SkinningPass::logStats()
	{
		const uint64_t frame = m_renderer->getFrameIndex();
		if (m_logStatsVar.get() == 0 || frame - m_lastStatsFrame < STATS_INTERVAL_IN_FRAMES) return;
		m_lastStatsFrame = frame;

		const PoseSlotManager& slotManager = m_renderer->getPoseSlotManager();
		const Vector<BufferHandle>& pages = slotManager.getVertexMemory().getCommittedPages();
		size_t pageCount = pages.size() - std::count(pages.begin(), pages.end(), BufferHandle(YAPT_NULL_HANDLE));
		YAPT_LOG_DEBUG("Skinning: %zu pose slots in %zu pages. This frame: %zu slots with %llu vertices skinned, %u meshlets updated. The meshlets of all slots were written again %llu times",
			slotManager.getActiveEntriesCount(), pageCount, slotManager.getUpdatedEntries().size(), (unsigned long long)m_skinnedVertexCount, m_counts.meshlets, (unsigned long long)m_boundsResetCount);
	}
}
