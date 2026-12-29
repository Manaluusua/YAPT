#include <Renderer/Shared/SceneInstanceData.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/BindlessMaterialManager.h>
#include <Renderer/Shared/BindlessMeshManager.h>
#include <Common/Profiler.h>
#include <Math/MathUtility.h>
#include <algorithm>

namespace YAPT
{
	SceneInstanceData::SceneInstanceData()
		:m_renderer(nullptr),
		m_materialMngr(nullptr),
		m_meshMngr(nullptr),
		m_materialAndMeshIndices(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, true, false),
		m_transformData(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, false, false),
		m_flags(RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_STORAGE_BUFFER, true, false),
		m_lastMaterialVersion(0)
	{

	}

	SceneInstanceData::~SceneInstanceData()
	{

	}

	void SceneInstanceData::init(CRenderer* rend, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr)
	{
		m_renderer = rend;
		m_materialMngr = matMngr;
		m_meshMngr = meshMngr;

		m_materialAndMeshIndices.init(m_renderer->getGfxHandle());
		m_transformData.init(m_renderer->getGfxHandle());
		m_flags.init(m_renderer->getGfxHandle());
	}

	void SceneInstanceData::shutdown()
	{
		m_materialAndMeshIndices.free();
		m_transformData.free();
		m_flags.free();
	}

	void SceneInstanceData::update()
	{
		YAPT_PROFILE_FUNCTION();
		//the entries of materials move when others are created or destroyed. Those of meshes and pose slots never do
		const uint64_t materialVersion = m_renderer->getMaterialManager().getVersion();
		const bool materialsChanged = materialVersion != m_lastMaterialVersion;
		m_lastMaterialVersion = materialVersion;
		m_changes.update(*m_renderer, materialsChanged);

		//only a new layout needs more room, and then everything is written
		const size_t capacity = m_flags.getAllocatedEntryCount();
		if (capacity == 0 || capacity < getInstanceCount())
		{
			const size_t newCapacity = std::max({ size_t(1), getInstanceCount(), 2 * capacity });
			m_materialAndMeshIndices.allocate(newCapacity, "RenderObjectsMaterialAndMeshIndicesBuffer");
			m_transformData.allocate(newCapacity, "RenderObjectsTransformsBuffer");
			m_flags.allocate(newCapacity, "RenderObjectsFlagsBuffer");
		}

		for (const InstanceChangeTracker::Range& range : m_changes.getChangedRanges())
		{
			writeInstances(range);
		}
	}

	void SceneInstanceData::writeInstances(const InstanceChangeTracker::Range& objects)
	{
		RenderObjectManager& mngr = m_renderer->getRenderObjectManager();
		const MeshIndex* meshes = mngr.getAllMeshes();
		const RenderObjectPose* poses = mngr.getAllPoses();
		const MaterialPerSubmeshArray* materials = mngr.getAllMaterials();
		const mat4* objToWorld = mngr.getAllWorldMatrices();
		const mat4* worldToObj = mngr.getAllWorldInverseMatrices();
		const uint32_t* flags = mngr.getAllFlags();

		const size_t endObject = objects.firstObject + objects.objectCount;
		const size_t firstInstance = getInstanceOffset(objects.firstObject);
		const size_t instanceCount = getInstanceOffset(endObject) - firstInstance;
		if (instanceCount == 0) return;

		uvec2p* indicesDst = reinterpret_cast<uvec2p*>(m_materialAndMeshIndices.map(firstInstance, instanceCount));
		RenderObjectTransformDataGPU* transformsDst = reinterpret_cast<RenderObjectTransformDataGPU*>(m_transformData.map(firstInstance, instanceCount));
		uint32_t* flagsDst = reinterpret_cast<uint32_t*>(m_flags.map(firstInstance, instanceCount));

		for (size_t i = objects.firstObject; i < endObject; ++i)
		{
			const size_t firstMeshEntry = m_meshMngr->getFirstEntryIndex(meshes[i], poses[i]);

			//glm keeps things in column major order, tranpose to get rows out easily
			const mat4 objToWorldT = glm::transpose(objToWorld[i]);
			const mat4 worldToObjT = glm::transpose(worldToObj[i]);
			const RenderObjectTransformDataGPU transform = { objToWorldT[0], objToWorldT[1], objToWorldT[2], worldToObjT[0], worldToObjT[1], worldToObjT[2] };

			const size_t submeshCount = getInstanceOffset(i + 1) - getInstanceOffset(i);
			for (size_t k = 0; k < submeshCount; ++k)
			{
				const size_t materialEntry = m_materialMngr->getEntryIndexForMaterialId(materials[i].getMaterialIDForSubmeshIndex(k));
				*indicesDst++ = uvec2p(materialEntry, firstMeshEntry + k);
				*transformsDst++ = transform;
				*flagsDst++ = flags[i];
			}
		}

		m_materialAndMeshIndices.unmap();
		m_transformData.unmap();
		m_flags.unmap();
	}
}
