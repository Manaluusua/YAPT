#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/PoseSlotManager.h>

#include <Math/MathUtility.h>
#include <Gfx/GfxBasicTypesUtility.h>
#include <algorithm>
#include <Common/Vector.h>
namespace YAPT
{
	static constexpr size_t MESH_BUFFER_INITIAL_SIZE = 128;
	static constexpr size_t MAX_SEPARATE_UPLOADS = 64;

	uvec2p packBufferInfo(uint32_t bufferIndex, uint32_t bufferStride, uint32_t bufferOffset)
	{
		glm::uvec2 v;
		v.x = bufferOffset;
		v.y = bufferStride << 16 | (bufferIndex & 0xFFFF);
		return v;
	}


	BindlessMeshManager::BindlessMeshManager() 
		:m_renderer(nullptr),
		m_gpuBuffer(ResourceUsageBits::RESOURCE_USAGE_COPY_DESTINATION | ResourceUsageBits::RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_meshletBuffer(ResourceUsageBits::RESOURCE_USAGE_COPY_DESTINATION | ResourceUsageBits::RESOURCE_USAGE_STORAGE_BUFFER, false, false)
	{

	}
	BindlessMeshManager::~BindlessMeshManager()
	{
		shutdown();
	}

	void BindlessMeshManager::init(CRenderer* renderer)
	{
		m_renderer = renderer;
		m_gpuBuffer.init(renderer->getGfxHandle());
		m_meshletBuffer.init(renderer->getGfxHandle());
		m_entryAllocator.grow(MESH_BUFFER_INITIAL_SIZE);
		m_meshletAllocator.grow(MESH_BUFFER_INITIAL_SIZE);

		syncMeshStateToGPU();
	}
	void BindlessMeshManager::update()
	{
		m_slotMeshletBoundsReset = false;
		if (m_renderer->getMeshManager().getVersion() != m_syncedVersion || m_renderer->getPoseSlotManager().getVersion() != m_syncedSlotVersion)
		{
			syncMeshStateToGPU();
		}
	}

	size_t BindlessMeshManager::getFirstEntryIndex(MeshIndex mesh, const RenderObjectPose& pose) const
	{
		return pose.hasSlot() ? m_slotRanges[pose.slot].entries.offset + pose.firstSubmesh : m_meshRanges[mesh].entries.offset;
	}

	uvec2p packVertexStream(const MeshInternal& mesh, const AttributeMapping& mapping, size_t firstVertex)
	{
		if (mapping.bufferIndex == uint32_t(-1))
		{
			return glm::uvec2(-1, -1);
		}

		const VertexBufferConfiguration& config = mesh.getLayoutInfo().vertexBufferConfigurations[mapping.bufferIndex];
		const MeshBufferBinding& bufferBinding = mesh.getVertexBuffer(mapping.bufferIndex);
		uint32_t bufferIndex = bufferBinding.buffer->getBindlessResourceArrayIndex();
		uint32_t stride = config.stride;
		size_t offset = bufferBinding.offsetInBytes + firstVertex * stride + config.offsetFromVertexStart[mapping.attributeIndex];

		//make sure we can fit the data in packing
		assert(offset < 0xFFFFFFFF);
		assert(bufferIndex < 0xFFFF);
		assert(stride < 0xFFFF);

		//from byteoffset to float/uint offset
		return packBufferInfo(bufferIndex, stride / 4, (uint32_t)offset / 4);
	}

	static MeshEntryGPU createMeshEntry(const MeshInternal& mesh, size_t submeshIndex, size_t meshletOffset)
	{
		MeshEntryGPU entry = {};

		const SubmeshDefinition& submesh = mesh.getSubmesh(submeshIndex);
		entry.indexCount = (uint32_t)submesh.indexCount;
		entry.boundsMin = vec3p(submesh.bounds.min);
		entry.boundsMax = vec3p(submesh.bounds.max);
		entry.meshletOffset = uint32_t(meshletOffset);
		entry.meshletCount = uint32_t(mesh.getSubmeshMeshletCount(submeshIndex));
		entry.skinnedFrame = 0xFFFFFFFF;

		//index buffer
		{
			const MeshBufferBinding& indexBufferBinding = mesh.getIndexBuffer();

			bool use16BitIndices = mesh.getIndexBufferFormat() == ResourceFormat::R16_UINT;
			size_t offsetInBytes = indexBufferBinding.offsetInBytes + submesh.indexOffset * getFormatSizeInBytes(mesh.getIndexBufferFormat());
			uint8_t extraOffset = offsetInBytes % 4;
			uint8_t stride = use16BitIndices ? 2 : 3;
			entry.indexBuffer = packBufferInfo(indexBufferBinding.buffer->getBindlessResourceArrayIndex(), (extraOffset << 8) | stride, uint32_t(offsetInBytes) / sizeof(uint32_t)); //16bit indices marked with stride of 2. If you change this, remember to change this assumptin in the shaders too!
		}

		//vertex data
		const MeshLayoutInfo& info = mesh.getLayoutInfo();
		entry.positionBuffer = packVertexStream(mesh, info.position0, submesh.vertexOffset);
		entry.normalBuffer = packVertexStream(mesh, info.normal0, submesh.vertexOffset);
		entry.tangentBuffer = packVertexStream(mesh, info.tangent0, submesh.vertexOffset);
		entry.uvBuffer = packVertexStream(mesh, info.uv0, submesh.vertexOffset);
		entry.previousPositionBuffer = glm::uvec2(-1, -1);
		return entry;
	}

	static size_t getMeshletCount(const MeshInternal& mesh)
	{
		size_t count = 0;
		for (size_t i = 0; i < mesh.getSubmeshCount(); ++i)
		{
			count += mesh.getSubmeshMeshletCount(i);
		}
		return count;
	}

	void BindlessMeshManager::resizeRange(CoalescingRangeAllocator& allocator, Range& range, size_t count)
	{
		if (range.count == count) return;

		if (range.count > 0)
		{
			allocator.free(range.offset, range.count);
		}
		range = Range();
		if (count == 0) return;

		size_t offset = allocator.allocate(count);
		if (offset == CoalescingRangeAllocator::INVALID_OFFSET)
		{
			size_t capacity = allocator.getCapacity();
			allocator.grow(std::max(capacity * 2, capacity + count));
			offset = allocator.allocate(count);
		}
		range.offset = offset;
		range.count = count;
	}

	template<typename T>
	bool BindlessMeshManager::upload(DynamicSizeGpuBufferHelper<T>& buffer, const char* bufferName, const CoalescingRangeAllocator& allocator, Range OwnerRanges::* rangeOfOwner,
		const Owner* changedOwners, size_t changedOwnerCount, bool writeEverything, void (BindlessMeshManager::* writeOwner)(const Owner&, char*))
	{
		if (buffer.getAllocatedEntryCount() < allocator.getCapacity())
		{
			buffer.allocate(allocator.getCapacity(), bufferName);
			writeEverything = true;
		}

		struct Upload
		{
			Range range;
			size_t firstOwner;
			size_t ownerCount;
		};
		Vector<Owner> owners;
		Vector<Upload> uploads;

		auto addOwner = [&](const Owner& owner)
		{
			if ((getRanges(owner).*rangeOfOwner).count > 0)
			{
				owners.push_back(owner);
			}
		};
		auto sortOwners = [&]()
		{
			std::sort(owners.begin(), owners.end(), [&](const Owner& a, const Owner& b) { return (getRanges(a).*rangeOfOwner).offset < (getRanges(b).*rangeOfOwner).offset; });
		};

		if (!writeEverything)
		{
			for (size_t i = 0; i < changedOwnerCount; ++i)
			{
				addOwner(changedOwners[i]);
			}
			sortOwners();
			for (size_t i = 0; i < owners.size(); ++i)
			{
				const Range& range = getRanges(owners[i]).*rangeOfOwner;
				if (!uploads.empty() && uploads.back().range.offset + uploads.back().range.count == range.offset)
				{
					uploads.back().range.count += range.count;
					++uploads.back().ownerCount;
				}
				else
				{
					uploads.push_back({ range, i, 1 });
				}
			}
			writeEverything = uploads.size() > MAX_SEPARATE_UPLOADS;
		}

		if (writeEverything)
		{
			owners.clear();
			uploads.clear();
			auto meshes = m_renderer->getMeshManager().getMeshIterator();
			for (MeshInternal* mesh = meshes.getCurrent(); mesh != nullptr; mesh = meshes.getNextValidEntry())
			{
				addOwner({ false, mesh->getID() });
			}
			auto slots = m_renderer->getPoseSlotManager().getPoseSlotIterator();
			for (const PoseSlotInternal* slot = slots.getCurrent(); slot != nullptr; slot = slots.getNextValidEntry())
			{
				addOwner({ true, slot->getID() });
			}
			if (owners.empty()) return true;

			sortOwners();
			const Range& last = getRanges(owners.back()).*rangeOfOwner;
			uploads.push_back({ { 0, last.offset + last.count }, 0, owners.size() });
		}

		for (const Upload& upload : uploads)
		{
			char* dst = buffer.map(upload.range.offset, upload.range.count);
			for (size_t i = upload.firstOwner; i < upload.firstOwner + upload.ownerCount; ++i)
			{
				size_t offsetInUpload = (getRanges(owners[i]).*rangeOfOwner).offset - upload.range.offset;
				(this->*writeOwner)(owners[i], dst + offsetInUpload * buffer.getAlignedEntrySize());
			}
			buffer.unmap();
		}
		return writeEverything;
	}

	static uvec2p getSkinnedStreamInfo(const PoseSlotInternal& slot, uint32_t streamOffset, const SubmeshDefinition& submesh, uint32_t strideInDwords)
	{
		if (streamOffset == PoseSlotMesh::NO_STREAM)
		{
			return glm::uvec2(-1, -1);
		}
		return packBufferInfo(slot.getVertexRange().pageBufferIndex, strideInDwords, streamOffset + uint32_t(submesh.vertexOffset) * strideInDwords);
	}

	void BindlessMeshManager::writeEntries(const Owner& owner, char* dst)
	{
		MeshManager& meshManager = m_renderer->getMeshManager();
		size_t meshletOffset = getRanges(owner).meshlets.offset;
		auto writeEntry = [&](const MeshEntryGPU& entry)
		{
			memcpy(dst, &entry, sizeof(entry));
			dst += m_gpuBuffer.getAlignedEntrySize();
			meshletOffset += entry.meshletCount;
		};

		if (!owner.isSlot)
		{
			const MeshInternal& mesh = *meshManager.getMeshInternal(owner.id);
			for (size_t i = 0; i < mesh.getSubmeshCount(); ++i)
			{
				writeEntry(createMeshEntry(mesh, i, meshletOffset));
			}
			return;
		}

		const PoseSlotInternal& slot = m_renderer->getPoseSlotManager().getPoseSlotInternal(owner.id);
		for (size_t meshIndex = 0; meshIndex < slot.getMeshCount(); ++meshIndex)
		{
			const PoseSlotMesh& slotMesh = slot.getMesh(meshIndex);
			const MeshInternal& mesh = *meshManager.getMeshInternal(slotMesh.mesh);
			for (size_t i = 0; i < mesh.getSubmeshCount(); ++i)
			{
				const SubmeshDefinition& submesh = mesh.getSubmesh(i);
				MeshEntryGPU entry = createMeshEntry(mesh, i, meshletOffset);
				entry.positionBuffer = getSkinnedStreamInfo(slot, slotMesh.positionOffset, submesh, 3);
				entry.previousPositionBuffer = getSkinnedStreamInfo(slot, slotMesh.previousPositionOffset, submesh, 3);
				entry.normalBuffer = getSkinnedStreamInfo(slot, slotMesh.normalOffset, submesh, 3);
				entry.tangentBuffer = getSkinnedStreamInfo(slot, slotMesh.tangentOffset, submesh, 4);
				entry.boundsMin = vec3p(slot.getBounds().min);
				entry.boundsMax = vec3p(slot.getBounds().max);
				entry.poseSlot = uint32_t(slot.getID()) + 1;
				entry.skinnedFrame = slot.getSkinnedFrame();
				writeEntry(entry);
			}
		}
	}

	void BindlessMeshManager::writeMeshlets(const Owner& owner, char* dst)
	{
		MeshManager& meshManager = m_renderer->getMeshManager();
		auto writeMesh = [&](const MeshInternal& mesh)
		{
			for (size_t i = 0; i < mesh.getSubmeshCount(); ++i)
			{
				const Vector<MeshletDefinition>& meshlets = mesh.getSubmeshMeshlets(i);
				memcpy(dst, meshlets.data(), meshlets.size() * sizeof(MeshletDefinition));
				if (owner.isSlot)
				{
					//the cones only fit the undeformed mesh
					for (size_t k = 0; k < meshlets.size(); ++k)
					{
						reinterpret_cast<MeshletDefinition*>(dst)[k].coneCutoff = 1.f;
					}
				}
				dst += meshlets.size() * m_meshletBuffer.getAlignedEntrySize();
			}
		};

		if (!owner.isSlot)
		{
			writeMesh(*meshManager.getMeshInternal(owner.id));
			return;
		}
		const PoseSlotInternal& slot = m_renderer->getPoseSlotManager().getPoseSlotInternal(owner.id);
		for (size_t i = 0; i < slot.getMeshCount(); ++i)
		{
			writeMesh(*meshManager.getMeshInternal(slot.getMesh(i).mesh));
		}
	}

	namespace
	{
		struct ChangedIds
		{
			Vector<size_t> changed;
			Vector<size_t> destroyed;
		};
	}

	//the change lists only cover the last commit
	template<typename Manager, typename Iterator>
	static ChangedIds getChangedIds(const Manager& manager, Iterator iter, size_t rangeCount, bool missedCommit)
	{
		ChangedIds ids;
		if (missedCommit)
		{
			Vector<bool> exists(rangeCount, false);
			for (auto* entry = iter.getCurrent(); entry != nullptr; entry = iter.getNextValidEntry())
			{
				ids.changed.push_back(entry->getID());
				exists[entry->getID()] = true;
			}
			for (size_t id = 0; id < exists.size(); ++id)
			{
				if (!exists[id])
				{
					ids.destroyed.push_back(id);
				}
			}
			return ids;
		}

		const size_t* entries;
		size_t count;
		manager.getDestroyedEntries(entries, count);
		ids.destroyed.assign(entries, entries + count);
		manager.getCreatedEntries(entries, count);
		ids.changed.assign(entries, entries + count);
		manager.getModifiedEntries(entries, count);
		for (size_t i = 0; i < count; ++i) ids.changed.push_back(entries[i]);
		return ids;
	}

	void BindlessMeshManager::syncMeshStateToGPU()
	{
		MeshManager& meshManager = m_renderer->getMeshManager();
		const PoseSlotManager& slotManager = m_renderer->getPoseSlotManager();
		bool missedCommit = meshManager.getDeltaBaseVersion() != m_syncedVersion || slotManager.getDeltaBaseVersion() != m_syncedSlotVersion;
		m_syncedVersion = meshManager.getVersion();
		m_syncedSlotVersion = slotManager.getVersion();

		if (m_meshRanges.size() <= meshManager.getHighestAllocatedIndex())
		{
			m_meshRanges.resize(meshManager.getHighestAllocatedIndex() + 1);
		}
		if (m_slotRanges.size() <= slotManager.getHighestAllocatedIndex())
		{
			m_slotRanges.resize(slotManager.getHighestAllocatedIndex() + 1);
		}

		ChangedIds meshes = getChangedIds(meshManager, meshManager.getMeshIterator(), m_meshRanges.size(), missedCommit);
		ChangedIds slots = getChangedIds(slotManager, slotManager.getPoseSlotIterator(), m_slotRanges.size(), missedCommit);

		auto resizeRanges = [this](OwnerRanges& ranges, size_t entryCount, size_t meshletCount)
		{
			resizeRange(m_entryAllocator, ranges.entries, entryCount);
			resizeRange(m_meshletAllocator, ranges.meshlets, meshletCount);
		};
		for (MeshIndex id : meshes.destroyed)
		{
			resizeRanges(m_meshRanges[id], 0, 0);
		}
		for (PoseSlotId id : slots.destroyed)
		{
			resizeRanges(m_slotRanges[id], 0, 0);
		}

		Vector<Owner> changedOwners;
		for (MeshIndex id : meshes.changed)
		{
			const MeshInternal& mesh = *meshManager.getMeshInternal(id);
			resizeRanges(m_meshRanges[id], mesh.getSubmeshCount(), getMeshletCount(mesh));
			changedOwners.push_back({ false, id });
		}
		for (PoseSlotId id : slots.changed)
		{
			const PoseSlotInternal& slot = slotManager.getPoseSlotInternal(id);
			size_t submeshCount = 0;
			size_t meshletCount = 0;
			for (size_t i = 0; i < slot.getMeshCount(); ++i)
			{
				const MeshInternal& mesh = *meshManager.getMeshInternal(slot.getMesh(i).mesh);
				submeshCount += mesh.getSubmeshCount();
				meshletCount += getMeshletCount(mesh);
			}
			resizeRanges(m_slotRanges[id], submeshCount, meshletCount);
			changedOwners.push_back({ true, id });
		}

		upload(m_gpuBuffer, "MeshesBuffer", m_entryAllocator, &OwnerRanges::entries, changedOwners.data(), changedOwners.size(), missedCommit, &BindlessMeshManager::writeEntries);
		m_slotMeshletBoundsReset = upload(m_meshletBuffer, "MeshletsBuffer", m_meshletAllocator, &OwnerRanges::meshlets, changedOwners.data(), changedOwners.size(), missedCommit, &BindlessMeshManager::writeMeshlets);
	}

	void BindlessMeshManager::shutdown()
	{
		m_gpuBuffer.free();
		m_meshletBuffer.free();
	}
}