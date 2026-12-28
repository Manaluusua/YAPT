#include <Renderer/Shared/Utility/AccelerationStructureHelper.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Renderer/Shared/PoseSlotManager.h>
#include <Renderer/Shared/SkinnedVertexMemory.h>
#include <Gfx/GfxBasicTypesUtility.h>
#include <algorithm>
#include <string.h>

namespace YAPT
{
	static constexpr size_t MIN_INSTANCE_CAPACITY = 256;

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
		m_instanceCount(0),
		m_lastMeshVersion(0),
		m_lastPoseSlotVersion(0),
		m_lastPoseVersion(0),
		m_lastRenderObjectVersion(0),
		m_lastAlphaMaskVersion(0),
		m_blasSetChanged(false),
		m_blasBuilt(false),
		m_isFirstUpdate(true),
		m_buildTopLevel(false)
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
	}

	bool AccelerationStructureHelper::needsUpdate(bool traced) const
	{
		const PoseSlotManager& slots = m_renderer->getPoseSlotManager();
		if (m_isFirstUpdate || m_renderer->getMeshManager().getVersion() != m_lastMeshVersion || slots.getVersion() != m_lastPoseSlotVersion) return true;
		return traced && (slots.getPoseVersion() != m_lastPoseVersion || isTopLevelOutdated());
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

	void AccelerationStructureHelper::updateMeshStructures()
	{
		//make sure our internal structure can hold all the potential blas handles
		MeshManager& mngr = m_renderer->getMeshManager();
		size_t requiredSize = mngr.getHighestAllocatedIndex() + 1;
		if (m_blasArrayPerMesh.size() < requiredSize)
		{
			m_blasArrayPerMesh.resize(requiredSize);
		}

		auto& blasHandlesToRelease = m_temporaryContainers.blasHandlesToRelease;
		auto addMesh = [this](const MeshInternal& mesh)
		{
			BLASArray& arr = m_blasArrayPerMesh[mesh.getID()];
			addNewStructures(mesh, nullptr, 0);
			arr.resize(mesh.getSubmeshCount());
			m_temporaryContainers.newBlasArrays.push_back(&arr);
		};

		//the delta lists only cover the last commit, rebuild everything if commits were missed since the last update
		uint64_t meshVersion = mngr.getVersion();
		bool upToDate = !m_isFirstUpdate && meshVersion == m_lastMeshVersion;
		bool fullRebuild = m_isFirstUpdate || (!upToDate && mngr.getDeltaBaseVersion() != m_lastMeshVersion);
		m_lastMeshVersion = meshVersion;

		if (fullRebuild)
		{
			for (BLASArray& arr : m_blasArrayPerMesh)
			{
				arr.pushToArrayAndClear(blasHandlesToRelease);
			}

			MeshManager::MeshIterator iter = mngr.getMeshIterator();
			for (const MeshInternal* mesh = iter.getCurrent(); mesh != nullptr; mesh = iter.getNextValidEntry())
			{
				addMesh(*mesh);
			}
		}
		else if (!upToDate)
		{
			const MeshIndex* meshIndices;
			size_t numberOfIndices;
			mngr.getCreatedEntries(meshIndices, numberOfIndices);
			for (size_t i = 0; i < numberOfIndices; ++i)
			{
				addMesh(*mngr.getMeshInternal(meshIndices[i]));
			}

			mngr.getDestroyedEntries(meshIndices, numberOfIndices);
			for (size_t i = 0; i < numberOfIndices; ++i)
			{
				m_blasArrayPerMesh[meshIndices[i]].pushToArrayAndClear(blasHandlesToRelease);
			}

			//Should probably check if the change actually affects the blas
			mngr.getModifiedEntries(meshIndices, numberOfIndices);
			for (size_t i = 0; i < numberOfIndices; ++i)
			{
				m_blasArrayPerMesh[meshIndices[i]].pushToArrayAndClear(blasHandlesToRelease);
				addMesh(*mngr.getMeshInternal(meshIndices[i]));
			}
		}
	}

	void AccelerationStructureHelper::releaseOutdatedPoseSlotStructures()
	{
		const PoseSlotManager& slots = m_renderer->getPoseSlotManager();
		if (slots.getVersion() == m_lastPoseSlotVersion) return;

		auto& blasHandlesToRelease = m_temporaryContainers.blasHandlesToRelease;
		if (slots.getDeltaBaseVersion() != m_lastPoseSlotVersion)
		{
			for (BLASArray& arr : m_blasArrayPerPoseSlot)
			{
				arr.pushToArrayAndClear(blasHandlesToRelease);
			}
			m_lastPoseVersion = 0;
		}
		else
		{
			const PoseSlotId* ids[2];
			size_t counts[2];
			slots.getDestroyedEntries(ids[0], counts[0]);
			slots.getModifiedEntries(ids[1], counts[1]);
			for (size_t list = 0; list < 2; ++list)
			{
				for (size_t i = 0; i < counts[list]; ++i)
				{
					if (ids[list][i] < m_blasArrayPerPoseSlot.size())
					{
						m_blasArrayPerPoseSlot[ids[list][i]].pushToArrayAndClear(blasHandlesToRelease);
					}
				}
			}
		}
		m_lastPoseSlotVersion = slots.getVersion();
	}

	void AccelerationStructureHelper::updatePoseSlotStructures()
	{
		PoseSlotManager& slots = m_renderer->getPoseSlotManager();
		if (slots.getPoseVersion() == m_lastPoseVersion) return;
		m_lastPoseVersion = slots.getPoseVersion();
		if (slots.getActiveEntriesCount() == 0) return;

		size_t requiredSize = slots.getHighestAllocatedIndex() + 1;
		if (m_blasArrayPerPoseSlot.size() < requiredSize)
		{
			m_blasArrayPerPoseSlot.resize(requiredSize);
		}

		PoseSlotManager::ConstPoseSlotIterator iter = slots.getPoseSlotIterator();
		for (const PoseSlotInternal* slot = iter.getCurrent(); slot != nullptr; slot = iter.getNextValidEntry())
		{
			BLASArray& arr = m_blasArrayPerPoseSlot[slot->getID()];
			if (arr.blasPerSubMesh.empty())
			{
				size_t submeshCount = 0;
				for (size_t i = 0; i < slot->getMeshCount(); ++i)
				{
					const MeshInternal* mesh = m_renderer->getMeshManager().getMeshInternal(slot->getMesh(i).mesh);
					addNewStructures(*mesh, slot, i);
					submeshCount += mesh->getSubmeshCount();
				}
				arr.resize(submeshCount);
				m_temporaryContainers.newBlasArrays.push_back(&arr);
			}
			else if (arr.poseVersion != slot->getPoseVersion())
			{
				for (BottomLevelAccelerationStructureHandle blas : arr.blasPerSubMesh)
				{
					m_blasesToBuild.push_back(blas);
				}
			}
			arr.poseVersion = slot->getPoseVersion();
		}
	}

	void AccelerationStructureHelper::updateBottomLevelStructures(bool traced)
	{
		assert(!hasBuilds());
		m_temporaryContainers.clear();
		auto& geomDefs = m_temporaryContainers.geomDefs;
		auto& blasDefs = m_temporaryContainers.blasDefs;
		auto& blasHandlesToRelease = m_temporaryContainers.blasHandlesToRelease;

		updateMeshStructures();
		releaseOutdatedPoseSlotStructures();
		if (traced)
		{
			updatePoseSlotStructures();
		}
		m_isFirstUpdate = false;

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
			}
			//behind the ones that are built again in place
			size_t blasOffset = m_blasesToBuild.size();
			m_blasesToBuild.resize(blasOffset + blasDefs.size());
			Gfx::allocateBottomLevelAccelerationStructures(m_renderer->getGfxHandle(), blasDefs.data(), blasDefs.size(), m_blasesToBuild.data() + blasOffset);
			for (BLASArray* arr : m_temporaryContainers.newBlasArrays)
			{
				blasOffset += arr->fill(m_blasesToBuild.data() + blasOffset);
			}
			m_blasSetChanged = true;
		}
		m_blasBuilt |= !m_blasesToBuild.empty();
	}

	bool AccelerationStructureHelper::areInstancesOutdated() const
	{
		if (m_tlasHandle == YAPT_NULL_HANDLE) return true;
		bool renderObjectsHaveChanges = m_renderer->getRenderObjectManager().getVersion() != m_lastRenderObjectVersion;
		//alpha tested materials make their instances non opaque
		bool alphaMaskChanges = m_renderer->getMaterialManager().getAlphaMaskVersion() != m_lastAlphaMaskVersion;

		return m_blasSetChanged || renderObjectsHaveChanges || alphaMaskChanges;
	}

	bool AccelerationStructureHelper::isTopLevelOutdated() const
	{
		return m_blasBuilt || areInstancesOutdated();
	}

	void AccelerationStructureHelper::updateTopLevelStructure(PerInstanceParamsCallback paramsCallback, void* userData)
	{
		if (!isTopLevelOutdated()) return;

		if (areInstancesOutdated())
		{
			updateInstances(paramsCallback, userData);
		}
		m_blasBuilt = false;
		m_buildTopLevel = true;
	}

	void AccelerationStructureHelper::updateInstances(PerInstanceParamsCallback paramsCallback, void* userData)
	{
		RenderObjectManager& mngr = m_renderer->getRenderObjectManager();
		m_lastRenderObjectVersion = mngr.getVersion();
		m_lastAlphaMaskVersion = m_renderer->getMaterialManager().getAlphaMaskVersion();

		auto& instanceDefs = m_temporaryContainers.instanceDefs;
		size_t numberOfRenderObjects = mngr.getNumberOfObjects();

		MeshIndex* meshes = mngr.getAllMeshes();
		const RenderObjectPose* poses = mngr.getAllPoses();
		mat4* transforms = mngr.getAllWorldMatrices();
		const RenderObjectId* ids = mngr.getAllIds();

		//one instance per submesh: reserve them all up front, the resizes below would otherwise reallocate for every render object
		size_t numberOfInstances = 0;
		for (size_t i = 0; i < numberOfRenderObjects; ++i)
		{
			numberOfInstances += m_blasArrayPerMesh[meshes[i]].blasPerSubMesh.size();
		}
		instanceDefs.reserve(instanceDefs.size() + numberOfInstances);

		for (size_t i = 0; i < numberOfRenderObjects; ++i)
		{
			const RenderObjectPose& pose = poses[i];
			const BLASArray& meshBlasArray = m_blasArrayPerMesh[meshes[i]];
			const BottomLevelAccelerationStructureHandle* blasPerSubmesh = pose.hasSlot() ? m_blasArrayPerPoseSlot[pose.slot].blasPerSubMesh.data() + pose.firstSubmesh : meshBlasArray.blasPerSubMesh.data();
			size_t submeshCount = meshBlasArray.blasPerSubMesh.size();
			size_t instanceDefsOffset = instanceDefs.size();
			instanceDefs.resize(instanceDefs.size() + submeshCount);

			for (size_t k = 0; k < submeshCount; ++k)
			{
				AccelerationStructureInstanceDefinition& def = instanceDefs[instanceDefsOffset + k];
				fillInstanceTransform(transforms[i], def.instanceToWorld);
				def.blas = blasPerSubmesh[k];
				paramsCallback(userData, i, ids[i], k, def.instanceID, def.instanceMask, def.hitGroupShaderTableOffset, def.forceNonOpaque);
			}
		}

		m_instanceCount = instanceDefs.size();
		if (m_tlasHandle == YAPT_NULL_HANDLE || m_instanceCount > m_instanceCapacity)
		{
			if (m_tlasHandle != YAPT_NULL_HANDLE)
			{
				Gfx::destroyTopLevelAccelerationStructures(m_renderer->getGfxHandle(), &m_tlasHandle, 1);
			}
			m_instanceCapacity = std::max({ m_instanceCount, 2 * m_instanceCapacity, MIN_INSTANCE_CAPACITY });
			m_tlasHandle = Gfx::allocateTopLevelAccelerationStructure(m_renderer->getGfxHandle(), m_instanceCapacity);
		}
		if (m_instanceCount > 0)
		{
			Gfx::setTopLevelAccelerationStructureInstances(m_renderer->getGfxHandle(), m_tlasHandle, 0, instanceDefs.data(), m_instanceCount);
		}
		m_blasSetChanged = false;
	}

	bool AccelerationStructureHelper::hasBuilds() const
	{
		return m_buildTopLevel || !m_blasesToBuild.empty();
	}

	void AccelerationStructureHelper::recordBuilds(CommandBufferHandle commandBuffer)
	{
		if (!m_blasesToBuild.empty())
		{
			Gfx::buildBottomLevelAccelerationStructures(m_renderer->getGfxHandle(), commandBuffer, m_blasesToBuild.data(), m_blasesToBuild.size());
			m_blasesToBuild.clear();
		}
		if (m_buildTopLevel)
		{
			Gfx::buildTopLevelAccelerationStructure(m_renderer->getGfxHandle(), commandBuffer, m_tlasHandle, m_instanceCount);
			m_buildTopLevel = false;
		}
	}
}
