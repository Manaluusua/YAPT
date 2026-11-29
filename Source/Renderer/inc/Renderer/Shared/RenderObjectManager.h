#pragma once
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/ChangeVersion.h>
#include <Common/TightlyPackedArray.h>
#include <Math/Math.h>
#include <Math/AABB.h>
#include <Gfx/GfxApi.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Common/RCObjectPtr.h>
#include <Common/JobSystem.h>
#include <Renderer/Shared/MaterialInternal.h>
#include <Renderer/Shared/MeshInternal.h>


namespace YAPT
{
	typedef TPAID RenderObjectId;
	constexpr RenderObjectId InvalidRenderObjectId = InvalidTPAID;
	constexpr size_t RENDEROBJECT_RENDERDATA_BUCKETS_COUNT = 6;
	constexpr size_t INVALID_RENDERDATA_INDEX = size_t(-1);

	class RenderObjectProxy;

	class CRenderer;
	class Material;

	class MeshManager;
	class MaterialManager;

	//read by pipelines in other modules: storage is a plain array, everything that allocates is out of line
	struct MaterialPerSubmeshArray
	{
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray();
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray(MaterialInternal** matPtr, size_t materialCount);
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray(MaterialInternal* material);
		RENDERER_MODULE_INTERFACE ~MaterialPerSubmeshArray();
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray(const MaterialPerSubmeshArray& other);
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray& operator=(const MaterialPerSubmeshArray& other);
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray(MaterialPerSubmeshArray&& other) noexcept;
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray& operator=(MaterialPerSubmeshArray&& other) noexcept;

		RENDERER_MODULE_INTERFACE void resize(size_t count);

		size_t size() const { return m_count; }
		bool empty() const { return m_count == 0; }
		MaterialIndex& operator[](size_t index) { return m_data[index]; }
		MaterialIndex operator[](size_t index) const { return m_data[index]; }

		MaterialIndex getMaterialIDForSubmeshIndex(size_t submesh) const
		{
			if (m_count == 0)
			{
				return InvalidMaterialId;
			}
			return submesh < m_count ? m_data[submesh] : m_data[m_count - 1];
		}

	private:
		MaterialIndex* m_data;
		size_t m_count;
	};

	class RenderObjectManager
	{
		friend class RenderObjectProxy;
	public:

		union RenderData
		{
			size_t index;
			void* ptr;
		};

		RenderObjectManager(GfxApiHandle gfx, MeshManager& meshMngr, MaterialManager& matMngr);
		~RenderObjectManager();

		RenderObjectProxy* createRenderObject();
		void renderObjectReleased(RenderObjectProxy* obj);

		void commitChanges();

		RENDERER_MODULE_INTERFACE void getCreatedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getDestroyedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getModifiedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const;

		RENDERER_MODULE_INTERFACE mat4& getWorldMatrixForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE mat4& getWorldInverseMatrixForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE MeshIndex getMeshForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray& getMaterialForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE AABB& getBoundsForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE RenderData* getRenderDataForId(RenderObjectId id, size_t renderDataIndex);

		RENDERER_MODULE_INTERFACE size_t getDataIndexForRenderObjectId(RenderObjectId id) const;
		RENDERER_MODULE_INTERFACE size_t getNumberOfObjects();
		RENDERER_MODULE_INTERFACE mat4* getAllWorldMatrices();
		RENDERER_MODULE_INTERFACE mat4* getAllWorldInverseMatrices();
		RENDERER_MODULE_INTERFACE MeshIndex* getAllMeshes();
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray* getAllMaterials();
		RENDERER_MODULE_INTERFACE AABB* getAllBounds();
		RENDERER_MODULE_INTERFACE const RenderObjectId* getAllIds();
		RENDERER_MODULE_INTERFACE RenderData* getAllRenderData(size_t renderDataIndex);
		RENDERER_MODULE_INTERFACE RenderObjectId getHighestId();

		bool hasChanges() const;
		//bumped on every commit that has created, modified or destroyed entries
		RENDERER_MODULE_INTERFACE uint64_t getVersion() const;
		//version the created/modified/destroyed lists apply on top of
		RENDERER_MODULE_INTERFACE uint64_t getDeltaBaseVersion() const;

		RENDERER_MODULE_INTERFACE size_t acquireRenderDataIndex();
		RENDERER_MODULE_INTERFACE void freeRenderDataIndex(size_t index);
		constexpr bool isValidRenderDataIndex(size_t index) { return index != INVALID_RENDERDATA_INDEX && index < RENDEROBJECT_RENDERDATA_BUCKETS_COUNT; }

		JobHandle issueTransformAndBoundsUpdateJobs(JobSystem& pool);
		

	private:
		enum class RenderObjectPropertyIndex
		{
			Id,
			Transform,
			Transform_Inverse,
			Bounds,
			Mesh,
			Material,
			RenderData0,
			RenderData1,
			RenderData2,
			RenderData3,
			RenderData4,
			RenderData5
		};

		

		struct UpdateBoundsItem
		{
			MeshManager* meshMngr;
			size_t entryOffset;
			size_t entryCount;
			const MeshIndex* meshes;
			const mat4* transforms;
			mat4* transformsInv;
			AABB* bounds;
		};

		typedef TightlyPackedArray<RenderObjectId, mat4, mat4, AABB, MeshIndex, MaterialPerSubmeshArray, RenderData, RenderData, RenderData, RenderData, RenderData, RenderData> RenderObjectContainer;
		static const size_t PEROBJECTDATA_GROW_COUNT;

		void renderObjectChanged(RenderObjectProxy* obj);
		void addToChangedListIfNotAdded(RenderObjectProxy* obj);

		RenderObjectId createRenderObjectEntry(const RenderObjectProxy* proxy);
		void replicateChanges(RenderObjectProxy* src, size_t destinationIndex);
		void fillMaterials(const std::vector<RCObjectPtr<Material>>& src, MaterialPerSubmeshArray& dst);

		GfxApiHandle m_gfx;
		MeshManager& m_meshMngr;
		MaterialManager& m_matMngr;

		std::vector<RenderObjectId> m_createdEntries;
		std::vector<RenderObjectId> m_modifiedEntries;
		std::vector<RenderObjectId> m_destroyedEntries;
		ChangeVersion m_version;

		RenderObjectContainer m_renderObjects;
		
		std::vector<UpdateBoundsItem> m_updateBoundsJobItems;

		std::vector<RenderObjectProxy*> m_changedRenderObjects;
		bool m_freeRenderDataIndices[RENDEROBJECT_RENDERDATA_BUCKETS_COUNT];
	};
}
