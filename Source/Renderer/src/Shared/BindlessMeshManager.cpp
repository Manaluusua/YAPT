#include <Renderer/Shared/BindlessMeshManager.h>
#include <Renderer/Shared/CRenderer.h>

#include <Math/MathUtility.h>
#include <Gfx/GfxBasicTypesUtility.h>
#include <algorithm>
#include <vector>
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
		MeshManager& meshManager = m_renderer->getMeshManager();
		if (meshManager.getVersion() != m_syncedVersion)
		{
			syncMeshStateToGPU();
		}
	}

	static uvec2p getPackedBufferInfo(const MeshInternal& mesh, const SubmeshDefinition& submesh, const AttributeMapping& mapping)
	{
		if (mapping.bufferIndex == uint32_t(-1))
		{
			return glm::uvec2(-1, -1);
		}

		const VertexBufferConfiguration& config = mesh.getLayoutInfo().vertexBufferConfigurations[mapping.bufferIndex];
		const MeshBufferBinding& bufferBinding = mesh.getVertexBuffer(mapping.bufferIndex);
		uint32_t bufferIndex = bufferBinding.buffer->getBindlessResourceArrayIndex();
		uint32_t stride = config.stride;
		size_t offset = bufferBinding.offsetInBytes + submesh.vertexOffset * stride + config.offsetFromVertexStart[mapping.attributeIndex];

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
		entry.positionBuffer = getPackedBufferInfo(mesh, submesh, info.position0);
		entry.normalBuffer = getPackedBufferInfo(mesh, submesh, info.normal0);
		entry.tangentBuffer = getPackedBufferInfo(mesh, submesh, info.tangent0);
		entry.uvBuffer = getPackedBufferInfo(mesh, submesh, info.uv0);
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

	template<typename T, typename WriteMesh>
	void BindlessMeshManager::uploadMeshes(DynamicSizeGpuBufferHelper<T>& buffer, const char* bufferName, const CoalescingRangeAllocator& allocator, Range MeshRanges::* rangeOfMesh,
		const MeshIndex* changedMeshes, size_t changedMeshCount, bool writeEverything, const WriteMesh& writeMesh)
	{
		if (buffer.getAllocatedEntryCount() < allocator.getCapacity())
		{
			buffer.allocate(allocator.getCapacity(), bufferName);
			writeEverything = true;
		}

		struct Upload
		{
			Range range;
			size_t firstMesh;
			size_t meshCount;
		};
		std::vector<MeshIndex> meshes;
		std::vector<Upload> uploads;

		auto addMesh = [&](MeshIndex id)
		{
			if ((m_meshRanges[id].*rangeOfMesh).count > 0)
			{
				meshes.push_back(id);
			}
		};
		auto sortMeshes = [&]()
		{
			std::sort(meshes.begin(), meshes.end(), [&](MeshIndex a, MeshIndex b) { return (m_meshRanges[a].*rangeOfMesh).offset < (m_meshRanges[b].*rangeOfMesh).offset; });
		};

		if (!writeEverything)
		{
			for (size_t i = 0; i < changedMeshCount; ++i)
			{
				addMesh(changedMeshes[i]);
			}
			sortMeshes();
			for (size_t i = 0; i < meshes.size(); ++i)
			{
				const Range& range = m_meshRanges[meshes[i]].*rangeOfMesh;
				if (!uploads.empty() && uploads.back().range.offset + uploads.back().range.count == range.offset)
				{
					uploads.back().range.count += range.count;
					++uploads.back().meshCount;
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
			meshes.clear();
			uploads.clear();
			auto iter = m_renderer->getMeshManager().getMeshIterator();
			for (MeshInternal* mesh = iter.getCurrent(); mesh != nullptr; mesh = iter.getNextValidEntry())
			{
				addMesh(mesh->getID());
			}
			if (meshes.empty()) return;

			sortMeshes();
			const Range& last = m_meshRanges[meshes.back()].*rangeOfMesh;
			uploads.push_back({ { 0, last.offset + last.count }, 0, meshes.size() });
		}

		for (const Upload& upload : uploads)
		{
			char* dst = buffer.map(upload.range.offset, upload.range.count);
			for (size_t i = upload.firstMesh; i < upload.firstMesh + upload.meshCount; ++i)
			{
				size_t offsetInUpload = (m_meshRanges[meshes[i]].*rangeOfMesh).offset - upload.range.offset;
				writeMesh(meshes[i], dst + offsetInUpload * buffer.getAlignedEntrySize());
			}
			buffer.unmap();
		}
	}

	void BindlessMeshManager::syncMeshStateToGPU()
	{
		MeshManager& meshManager = m_renderer->getMeshManager();
		//the change lists only cover the last commit
		bool missedCommit = meshManager.getDeltaBaseVersion() != m_syncedVersion;
		m_syncedVersion = meshManager.getVersion();

		if (m_meshRanges.size() <= meshManager.getHighestAllocatedIndex())
		{
			m_meshRanges.resize(meshManager.getHighestAllocatedIndex() + 1);
		}

		std::vector<MeshIndex> changedMeshes;
		std::vector<MeshIndex> destroyedMeshes;
		if (missedCommit)
		{
			std::vector<bool> exists(m_meshRanges.size(), false);
			auto iter = meshManager.getMeshIterator();
			for (MeshInternal* mesh = iter.getCurrent(); mesh != nullptr; mesh = iter.getNextValidEntry())
			{
				changedMeshes.push_back(mesh->getID());
				exists[mesh->getID()] = true;
			}
			for (MeshIndex id = 0; id < exists.size(); ++id)
			{
				if (!exists[id])
				{
					destroyedMeshes.push_back(id);
				}
			}
		}
		else
		{
			const MeshIndex* ids;
			size_t count;
			meshManager.getDestroyedEntries(ids, count);
			destroyedMeshes.assign(ids, ids + count);
			meshManager.getCreatedEntries(ids, count);
			changedMeshes.assign(ids, ids + count);
			meshManager.getModifiedEntries(ids, count);
			changedMeshes.insert(changedMeshes.end(), ids, ids + count);
		}

		for (MeshIndex id : destroyedMeshes)
		{
			resizeRange(m_entryAllocator, m_meshRanges[id].entries, 0);
			resizeRange(m_meshletAllocator, m_meshRanges[id].meshlets, 0);
		}
		for (MeshIndex id : changedMeshes)
		{
			const MeshInternal& mesh = *meshManager.getMeshInternal(id);
			resizeRange(m_entryAllocator, m_meshRanges[id].entries, mesh.getSubmeshCount());
			resizeRange(m_meshletAllocator, m_meshRanges[id].meshlets, getMeshletCount(mesh));
		}

		uploadMeshes(m_gpuBuffer, "MeshesBuffer", m_entryAllocator, &MeshRanges::entries, changedMeshes.data(), changedMeshes.size(), missedCommit, [&](MeshIndex id, char* dst)
			{
				const MeshInternal& mesh = *meshManager.getMeshInternal(id);
				size_t meshletOffset = m_meshRanges[id].meshlets.offset;
				for (size_t i = 0; i < mesh.getSubmeshCount(); ++i)
				{
					MeshEntryGPU entry = createMeshEntry(mesh, i, meshletOffset);
					memcpy(dst + i * m_gpuBuffer.getAlignedEntrySize(), &entry, sizeof(entry));
					meshletOffset += entry.meshletCount;
				}
			});

		uploadMeshes(m_meshletBuffer, "MeshletsBuffer", m_meshletAllocator, &MeshRanges::meshlets, changedMeshes.data(), changedMeshes.size(), missedCommit, [&](MeshIndex id, char* dst)
			{
				const MeshInternal& mesh = *meshManager.getMeshInternal(id);
				for (size_t i = 0; i < mesh.getSubmeshCount(); ++i)
				{
					const std::vector<MeshletDefinition>& meshlets = mesh.getSubmeshMeshlets(i);
					memcpy(dst, meshlets.data(), meshlets.size() * sizeof(MeshletDefinition));
					dst += meshlets.size() * m_meshletBuffer.getAlignedEntrySize();
				}
			});
	}

	void BindlessMeshManager::shutdown()
	{
		m_gpuBuffer.free();
		m_meshletBuffer.free();
	}
}