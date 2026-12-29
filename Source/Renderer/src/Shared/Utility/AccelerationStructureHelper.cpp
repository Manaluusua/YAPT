#include <Renderer/Shared/Utility/AccelerationStructureHelper.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/SkinnedVertexMemory.h>
#include <Renderer/Shared/RendererVariables.h>
#include <Gfx/GfxBasicTypesUtility.h>
#include <algorithm>
#include <string.h>

namespace YAPT
{
	static constexpr size_t MIN_INSTANCE_CAPACITY = 256;
	//more than there are between the updates of a pose with a low update rate
	static constexpr uint64_t HELD_FRAMES_BEFORE_REBUILD = 60;
	static constexpr uint64_t STATS_INTERVAL_IN_FRAMES = 60;

	void fillGeometryDefinitions(const MeshInternal* mesh, AccelerationStructureGeometryDefinition* targetDef)
	{
		const MeshLayoutInfo& info = mesh->getLayoutInfo();
		const VertexBufferConfiguration& vertexBufferConfig = info.vertexBufferConfigurations[info.position0.bufferIndex];
		const MeshBufferBinding& vBuffer = mesh->getVertexBuffer(info.position0.bufferIndex);
		const MeshBufferBinding& iBuffer = mesh->getIndexBuffer();

		for (size_t i = 0; i < mesh->getSubmeshCount(); ++i)
		{
			AccelerationStructureGeometryDefinition& geom = targetDef[i];
			const SubmeshDefinition& sm = mesh->getSubmesh(i);
			geom.vertexCount = info.numberOfVertices - sm.vertexOffset;
			geom.vertexStrideInBytes = vertexBufferConfig.stride;
			geom.vertexBufferOffsetInBytes = vBuffer.offsetInBytes + sm.vertexOffset * vertexBufferConfig.stride + vertexBufferConfig.offsetFromVertexStart[info.position0.attributeIndex];
			geom.vertexFormat = vertexBufferConfig.attributes[info.position0.attributeIndex].format;
			geom.indexCount = sm.indexCount;
			geom.indexBufferOffsetInBytes = iBuffer.offsetInBytes + sm.indexOffset * getFormatSizeInBytes(mesh->getIndexBufferFormat());
			geom.indexFormat = mesh->getIndexBufferFormat();

			geom.vertexBuffer = vBuffer.buffer->getResourceHandle();
			geom.indexBuffer = iBuffer.buffer->getResourceHandle();

			geom.worldMatrixBuffer = YAPT_NULL_HANDLE;
			geom.worldMatrixBufferOffsetInBytes = 0;
		}

	}

	static void useSkinnedPositions(const MeshInternal& mesh, const PoseSlotMesh& skinned, BufferHandle page, AccelerationStructureGeometryDefinition* targetDef)
	{
		constexpr size_t STRIDE = 3 * sizeof(float);
		for (size_t i = 0; i < mesh.getSubmeshCount(); ++i)
		{
			targetDef[i].vertexBuffer = page;
			targetDef[i].vertexFormat = ResourceFormat::RGB32_SFLOAT;
			targetDef[i].vertexStrideInBytes = STRIDE;
			targetDef[i].vertexBufferOffsetInBytes = size_t(skinned.positionOffset) * sizeof(uint32_t) + mesh.getSubmesh(i).vertexOffset * STRIDE;
		}
	}

	static void fillInstanceTransform(const mat4& src, float dst[12])
	{

		dst[0] = src[0][0];
		dst[1] = src[1][0];
		dst[2] = src[2][0];
		dst[3] = src[3][0];

		dst[4] = src[0][1];
		dst[5] = src[1][1];
		dst[6] = src[2][1];
		dst[7] = src[3][1];

		dst[8] = src[0][2];
		dst[9] = src[1][2];
		dst[10] = src[2][2];
		dst[11] = src[3][2];
	}


	AccelerationStructureHelper::AccelerationStructureHelper()
		:m_renderer(nullptr),
		m_tlasHandle(YAPT_NULL_HANDLE),
		m_instanceCapacity(0),
		m_lastMeshVersion(0),
		m_lastPoseSlotVersion(0),
		m_lastPoseVersion(0),
		m_nextRebuildFrame(UINT64_MAX),
		m_lastAlphaMaskVersion(0),
		m_blasSetChanged(false),
		m_blasBuilt(false),
		m_meshStructuresMissing(true),
		m_buildTopLevel(false),
		m_lastStatsFrame(0)
	{
		m_blasArrayPerMesh.resize(256);
	}
	AccelerationStructureHelper::~AccelerationStructureHelper()
	{
		deinit();
	}


	void AccelerationStructureHelper::deinit()
	{
		m_temporaryContainers.clear();

		for (Vector<BLASArray>* arrays : { &m_blasArrayPerMesh, &m_blasArrayPerPoseSlot })
		{
			for (BLASArray& arr : *arrays)
			{
				arr.pushToArrayAndClear(m_temporaryContainers.blasHandlesToRelease);
			}
		}
		if (m_temporaryContainers.blasHandlesToRelease.size() > 0)
		{
			Gfx::destroyBottomLevelAccelerationStructures(m_renderer->getGfxHandle(), m_temporaryContainers.blasHandlesToRelease.data(), m_temporaryContainers.blasHandlesToRelease.size());
		}

		if (m_tlasHandle != YAPT_NULL_HANDLE)
		{
			Gfx::destroyTopLevelAccelerationStructures(m_renderer->getGfxHandle(), &m_tlasHandle, 1);
			m_tlasHandle = YAPT_NULL_HANDLE;
		}

	}

	void AccelerationStructureHelper::init(CRenderer* renderer)
	{
		m_renderer = renderer;
		m_tlasHandle = YAPT_NULL_HANDLE;
		const CRendererConfiguration& config = renderer->getConcreteRendererConfiguration();
		m_maxRefitsVar = config.getIntVariable(RVARNAME_POSE_SLOTS_MAX_REFITS);
		m_rebuildTriangleBudgetVar = config.getIntVariable(RVARNAME_POSE_SLOTS_REBUILD_TRIANGLE_BUDGET);
		m_logStatsVar = config.getOptionsVariable(RVARNAME_SKINNING_LOG_STATS);
	}

	bool AccelerationStructureHelper::needsUpdate(bool traced) const
	{
		if (m_renderer->getMeshManager().getVersion() != m_lastMeshVersion || m_renderer->getPoseSlotManager().getVersion() != m_lastPoseSlotVersion) return true;
		return traced && (m_meshStructuresMissing || arePoseSlotStructuresOutdated() || isTopLevelOutdated());
	}

	//for now put all geometry to different BLAS structures. Later on could mark meshes that could be put to the same BLAS?
	void AccelerationStructureHelper::addNewStructures(const MeshInternal& mesh, const PoseSlotInternal* slot, size_t meshIndexInSlot)
	{
		auto& geomDefs = m_temporaryContainers.geomDefs;
		size_t offset = geomDefs.size();
		geomDefs.resize(offset + mesh.getSubmeshCount());
		fillGeometryDefinitions(&mesh, geomDefs.data() + offset);
		if (slot != nullptr)
		{
			BufferHandle page = m_renderer->getPoseSlotManager().getVertexMemory().getCommittedPages()[slot->getVertexRange().page];
			useSkinnedPositions(mesh, slot->getMesh(meshIndexInSlot), page, geomDefs.data() + offset);
		}
	}

	//of destroyed and modified entries, or of all when commits were missed. Returns whether anything changed since lastVersion
	template<typename Manager>
	bool AccelerationStructureHelper::releaseOutdatedStructures(const Manager& mngr, uint64_t& lastVersion, Vector<BLASArray>& arrays)
	{
		if (mngr.getVersion() == lastVersion) return false;

		auto& blasHandlesToRelease = m_temporaryContainers.blasHandlesToRelease;
		if (mngr.getDeltaBaseVersion() != lastVersion)
		{
			for (BLASArray& arr : arrays)
			{
				arr.pushToArrayAndClear(blasHandlesToRelease);
			}
		}
		else
		{
			const size_t* ids[2];
			size_t counts[2];
			mngr.getDestroyedEntries(ids[0], counts[0]);
			//Should probably check if the change actually affects the blas
			mngr.getModifiedEntries(ids[1], counts[1]);
			for (size_t list = 0; list < 2; ++list)
			{
				for (size_t i = 0; i < counts[list]; ++i)
				{
					if (ids[list][i] < arrays.size())
					{
						arrays[ids[list][i]].pushToArrayAndClear(blasHandlesToRelease);
					}
				}
			}
		}
		lastVersion = mngr.getVersion();
		return true;
	}

	void AccelerationStructureHelper::addMissingMeshStructures()
	{
		if (!m_meshStructuresMissing) return;
		m_meshStructuresMissing = false;

		MeshManager& meshes = m_renderer->getMeshManager();
		size_t requiredSize = meshes.getHighestAllocatedIndex() + 1;
		if (m_blasArrayPerMesh.size() < requiredSize)
		{
			m_blasArrayPerMesh.resize(requiredSize);
		}

		MeshManager::MeshIterator iter = meshes.getMeshIterator();
		for (const MeshInternal* mesh = iter.getCurrent(); mesh != nullptr; mesh = iter.getNextValidEntry())
		{
			BLASArray& arr = m_blasArrayPerMesh[mesh->getID()];
			if (!arr.blasPerSubMesh.empty()) continue;

			addNewStructures(*mesh, nullptr, 0);
			arr.resize(mesh->getSubmeshCount());
			m_temporaryContainers.newBlasArrays.push_back(&arr);
		}
	}

	bool AccelerationStructureHelper::arePoseSlotStructuresOutdated() const
	{
		return m_renderer->getPoseSlotManager().getPoseVersion() != m_lastPoseVersion || m_renderer->getFrameIndex() >= m_nextRebuildFrame;
	}

	void AccelerationStructureHelper::updatePoseSlotStructures()
	{
		if (!arePoseSlotStructuresOutdated()) return;

		PoseSlotManager& slots = m_renderer->getPoseSlotManager();
		m_lastPoseVersion = slots.getPoseVersion();
		m_nextRebuildFrame = UINT64_MAX;
		if (slots.getActiveEntriesCount() == 0) return;

		size_t requiredSize = slots.getHighestAllocatedIndex() + 1;
		if (m_blasArrayPerPoseSlot.size() < requiredSize)
		{
			m_blasArrayPerPoseSlot.resize(requiredSize);
		}

		const uint64_t frame = m_renderer->getFrameIndex();
		const uint32_t maxRefits = uint32_t(m_maxRefitsVar.get());
		PoseSlotManager::ConstPoseSlotIterator iter = slots.getPoseSlotIterator();
		for (const PoseSlotInternal* slot = iter.getCurrent(); slot != nullptr; slot = iter.getNextValidEntry())
		{
			BLASArray& arr = m_blasArrayPerPoseSlot[slot->getID()];
			const bool isNew = arr.blasPerSubMesh.empty();
			const bool hasNewPose = isNew || arr.poseVersion != slot->getPoseVersion();
			if (hasNewPose)
			{
				arr.poseVersion = slot->getPoseVersion();
				arr.poseFrame = frame;
			}

			if (isNew)
			{
				size_t submeshCount = 0;
				arr.buildFrame = frame;
				arr.refitCount = 0;
				arr.triangleCount = 0;
				for (size_t i = 0; i < slot->getMeshCount(); ++i)
				{
					const MeshInternal* mesh = m_renderer->getMeshManager().getMeshInternal(slot->getMesh(i).mesh);
					addNewStructures(*mesh, slot, i);
					submeshCount += mesh->getSubmeshCount();
					for (size_t k = 0; k < mesh->getSubmeshCount(); ++k)
					{
						arr.triangleCount += uint32_t(mesh->getSubmesh(k).indexCount / 3);
					}
				}
				arr.resize(submeshCount);
				m_temporaryContainers.newBlasArrays.push_back(&arr);
			}
			else if (hasNewPose ? arr.refitCount >= maxRefits : arr.refitCount > 0 && frame - arr.poseFrame >= HELD_FRAMES_BEFORE_REBUILD)
			{
				m_temporaryContainers.poseSlotsToRebuild.push_back(&arr);
			}
			else if (hasNewPose)
			{
				updateInPlace(arr, true);
			}
			else if (arr.refitCount > 0)
			{
				waitForRebuild(arr);
			}
		}
		rebuildPoseSlotStructures();
	}

	void AccelerationStructureHelper::rebuildPoseSlotStructures()
	{
		const uint64_t frame = m_renderer->getFrameIndex();
		const bool hasBudget = m_maxRefitsVar.get() > 0;
		const size_t budget = size_t(m_rebuildTriangleBudgetVar.get());

		Vector<BLASArray*>& due = m_temporaryContainers.poseSlotsToRebuild;
		std::sort(due.begin(), due.end(), [](const BLASArray* a, const BLASArray* b) { return a->buildFrame < b->buildFrame; });

		size_t rebuiltTriangles = 0;
		m_stats.waiting = 0;
		for (BLASArray* arr : due)
		{
			if (!hasBudget || rebuiltTriangles == 0 || rebuiltTriangles + arr->triangleCount <= budget)
			{
				rebuiltTriangles += arr->triangleCount;
				updateInPlace(*arr, false);
				continue;
			}

			++m_stats.waiting;
			if (arr->poseFrame == frame)
			{
				updateInPlace(*arr, true);
			}
			else
			{
				waitForRebuild(*arr);
			}
		}
		m_stats.maxTrianglesPerFrame = std::max(m_stats.maxTrianglesPerFrame, rebuiltTriangles);
	}

	void AccelerationStructureHelper::updateInPlace(BLASArray& arr, bool refit)
	{
		for (BottomLevelAccelerationStructureHandle blas : arr.blasPerSubMesh)
		{
			m_bottomLevelBuilds.push_back({ blas, refit });
		}

		if (refit)
		{
			++arr.refitCount;
			++m_stats.refits;
			waitForRebuild(arr);
		}
		else
		{
			arr.refitCount = 0;
			arr.buildFrame = m_renderer->getFrameIndex();
			++m_stats.rebuilds;
		}
	}

	void AccelerationStructureHelper::waitForRebuild(const BLASArray& arr)
	{
		m_nextRebuildFrame = std::min(m_nextRebuildFrame, arr.poseFrame + HELD_FRAMES_BEFORE_REBUILD);
	}

	void AccelerationStructureHelper::logStats()
	{
		const uint64_t frame = m_renderer->getFrameIndex();
		if (m_logStatsVar.get() == 0 || frame - m_lastStatsFrame < STATS_INTERVAL_IN_FRAMES) return;

		YAPT_LOG_DEBUG("Acceleration structures of pose slots: %llu refits and %llu rebuilds so far. Since the last line at most %zu triangles were rebuilt in a frame, %zu slots wait for a rebuild",
			(unsigned long long)m_stats.refits, (unsigned long long)m_stats.rebuilds, m_stats.maxTrianglesPerFrame, m_stats.waiting);
		m_lastStatsFrame = frame;
		m_stats.maxTrianglesPerFrame = 0;
	}

	void AccelerationStructureHelper::updateBottomLevelStructures(bool traced)
	{
		assert(!hasBuilds());
		m_temporaryContainers.clear();
		auto& geomDefs = m_temporaryContainers.geomDefs;
		auto& blasDefs = m_temporaryContainers.blasDefs;
		auto& blasHandlesToRelease = m_temporaryContainers.blasHandlesToRelease;

		m_meshStructuresMissing |= releaseOutdatedStructures(m_renderer->getMeshManager(), m_lastMeshVersion, m_blasArrayPerMesh);
		if (releaseOutdatedStructures(m_renderer->getPoseSlotManager(), m_lastPoseSlotVersion, m_blasArrayPerPoseSlot))
		{
			m_lastPoseVersion = 0;
		}

		size_t firstPoseSlotGeometry = 0;
		if (traced)
		{
			addMissingMeshStructures();
			firstPoseSlotGeometry = geomDefs.size();
			updatePoseSlotStructures();
		}

		if (blasHandlesToRelease.size() > 0)
		{
			Gfx::destroyBottomLevelAccelerationStructures(m_renderer->getGfxHandle(), blasHandlesToRelease.data(), blasHandlesToRelease.size());
			m_blasSetChanged = true;
		}

		if (geomDefs.size() > 0)
		{
			YAPT_LOG_DEBUG("Building %zu new bottom level acceleration structures", geomDefs.size());
			blasDefs.resize(geomDefs.size());
			for (size_t i = 0; i < geomDefs.size(); ++i)
			{
				blasDefs[i].geometryDefinitionCount = 1;
				blasDefs[i].geometryDefinitions = &geomDefs[i];
				blasDefs[i].allowUpdate = i >= firstPoseSlotGeometry;
			}
			auto& newBlases = m_temporaryContainers.newBlases;
			newBlases.resize(blasDefs.size());
			Gfx::allocateBottomLevelAccelerationStructures(m_renderer->getGfxHandle(), blasDefs.data(), blasDefs.size(), newBlases.data());
			size_t blasOffset = 0;
			for (BLASArray* arr : m_temporaryContainers.newBlasArrays)
			{
				blasOffset += arr->fill(newBlases.data() + blasOffset);
			}
			for (BottomLevelAccelerationStructureHandle blas : newBlases)
			{
				m_bottomLevelBuilds.push_back({ blas, false });
			}
			m_blasSetChanged = true;
		}
		m_blasBuilt |= !m_bottomLevelBuilds.empty();
	}

	bool AccelerationStructureHelper::areAllInstancesOutdated() const
	{
		//alpha tested materials make their instances non opaque
		const bool alphaMaskChanged = m_renderer->getMaterialManager().getAlphaMaskVersion() != m_lastAlphaMaskVersion;
		return m_tlasHandle == YAPT_NULL_HANDLE || m_blasSetChanged || alphaMaskChanged;
	}

	bool AccelerationStructureHelper::areInstancesOutdated() const
	{
		return areAllInstancesOutdated() || m_instanceChanges.isOutdated(*m_renderer);
	}

	bool AccelerationStructureHelper::isTopLevelOutdated() const
	{
		return m_blasBuilt || areInstancesOutdated();
	}

	void AccelerationStructureHelper::updateTopLevelStructure()
	{
		if (!isTopLevelOutdated()) return;

		if (areInstancesOutdated())
		{
			updateInstances();
		}
		m_blasBuilt = false;
		m_buildTopLevel = true;
	}

	void AccelerationStructureHelper::updateInstances()
	{
		m_instanceChanges.update(*m_renderer, areAllInstancesOutdated());
		m_lastAlphaMaskVersion = m_renderer->getMaterialManager().getAlphaMaskVersion();
		m_blasSetChanged = false;

		//only a new layout needs more room, and then everything is written
		const size_t instanceCount = m_instanceChanges.getInstanceCount();
		if (m_tlasHandle == YAPT_NULL_HANDLE || instanceCount > m_instanceCapacity)
		{
			if (m_tlasHandle != YAPT_NULL_HANDLE)
			{
				Gfx::destroyTopLevelAccelerationStructures(m_renderer->getGfxHandle(), &m_tlasHandle, 1);
			}
			m_instanceCapacity = std::max({ instanceCount, 2 * m_instanceCapacity, MIN_INSTANCE_CAPACITY });
			m_tlasHandle = Gfx::allocateTopLevelAccelerationStructure(m_renderer->getGfxHandle(), m_instanceCapacity);
		}

		for (const InstanceChangeTracker::Range& range : m_instanceChanges.getChangedRanges())
		{
			writeInstances(range);
		}
	}

	void AccelerationStructureHelper::writeInstances(const InstanceChangeTracker::Range& objects)
	{
		RenderObjectManager& mngr = m_renderer->getRenderObjectManager();
		MaterialManager& materialMngr = m_renderer->getMaterialManager();
		const MeshIndex* meshes = mngr.getAllMeshes();
		const RenderObjectPose* poses = mngr.getAllPoses();
		const MaterialPerSubmeshArray* materials = mngr.getAllMaterials();
		const mat4* transforms = mngr.getAllWorldMatrices();

		const size_t endObject = objects.firstObject + objects.objectCount;
		const size_t firstInstance = m_instanceChanges.getInstanceOffset(objects.firstObject);
		const size_t instanceCount = m_instanceChanges.getInstanceOffset(endObject) - firstInstance;
		if (instanceCount == 0) return;

		auto& instanceDefs = m_temporaryContainers.instanceDefs;
		instanceDefs.resize(instanceCount);
		for (size_t i = objects.firstObject; i < endObject; ++i)
		{
			const RenderObjectPose& pose = poses[i];
			const BottomLevelAccelerationStructureHandle* blasPerSubmesh = pose.hasSlot() ? m_blasArrayPerPoseSlot[pose.slot].blasPerSubMesh.data() + pose.firstSubmesh : m_blasArrayPerMesh[meshes[i]].blasPerSubMesh.data();
			const size_t objectOffset = m_instanceChanges.getInstanceOffset(i);
			const size_t submeshCount = m_instanceChanges.getInstanceOffset(i + 1) - objectOffset;
			for (size_t k = 0; k < submeshCount; ++k)
			{
				const MaterialIndex material = materials[i].getMaterialIDForSubmeshIndex(k);
				AccelerationStructureInstanceDefinition& def = instanceDefs[objectOffset + k - firstInstance];
				fillInstanceTransform(transforms[i], def.instanceToWorld);
				def.blas = blasPerSubmesh[k];
				def.instanceID = uint32_t(objectOffset + k);
				def.instanceMask = ~0u;
				def.hitGroupShaderTableOffset = 0;
				//alpha tested materials need their candidate hits reported
				def.forceNonOpaque = material != InvalidMaterialId && materialMngr.getMaterialInternal(material)->getMaterialParams().alphaCutoff > 0.f;
			}
		}
		Gfx::setTopLevelAccelerationStructureInstances(m_renderer->getGfxHandle(), m_tlasHandle, firstInstance, instanceDefs.data(), instanceCount);
	}

	bool AccelerationStructureHelper::hasBuilds() const
	{
		return m_buildTopLevel || !m_bottomLevelBuilds.empty();
	}

	void AccelerationStructureHelper::recordBuilds(CommandBufferHandle commandBuffer)
	{
		if (!m_bottomLevelBuilds.empty())
		{
			Gfx::buildBottomLevelAccelerationStructures(m_renderer->getGfxHandle(), commandBuffer, m_bottomLevelBuilds.data(), m_bottomLevelBuilds.size());
			m_bottomLevelBuilds.clear();
		}
		if (m_buildTopLevel)
		{
			Gfx::buildTopLevelAccelerationStructure(m_renderer->getGfxHandle(), commandBuffer, m_tlasHandle, m_instanceChanges.getInstanceCount());
			m_buildTopLevel = false;
		}
	}
}
