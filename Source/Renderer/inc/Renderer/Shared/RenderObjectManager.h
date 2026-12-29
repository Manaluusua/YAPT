#pragma once
#include <Renderer/CommonDefines.h>
#include <Common/Vector.h>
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
	class PoseSlotManager;

	//most objects have one material, so that one is stored without a heap allocation
	struct MaterialPerSubmeshArray
	{
		MaterialPerSubmeshArray() = default;
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray(MaterialInternal** matPtr, size_t materialCount);
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray(MaterialInternal* material);

		void resize(size_t count) { m_materials.resize(count, InvalidMaterialId); }

		size_t size() const { return m_materials.size(); }
		bool empty() const { return m_materials.empty(); }
		MaterialIndex& operator[](size_t index) { return m_materials[index]; }
		MaterialIndex operator[](size_t index) const { return m_materials[index]; }

		MaterialIndex getMaterialIDForSubmeshIndex(size_t submesh) const
		{
			if (m_materials.empty())
			{
				return InvalidMaterialId;
			}
			return submesh < m_materials.size() ? m_materials[submesh] : m_materials.back();
		}

	private:
		Vector<MaterialIndex, 1> m_materials;
	};

	//what a render object shows instead of its undeformed mesh
	struct RenderObjectPose
	{
		static constexpr uint32_t NO_SLOT = uint32_t(-1);

		uint32_t slot = NO_SLOT;
		uint32_t firstSubmesh = 0; //of the object's mesh, among the submeshes of all meshes of the slot

		bool hasSlot() const { return slot != NO_SLOT; }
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

		RenderObjectManager(GfxApiHandle gfx, MeshManager& meshMngr, MaterialManager& matMngr, const PoseSlotManager& poseSlotMngr);
		~RenderObjectManager();

		RenderObjectProxy* createRenderObject();
		void renderObjectReleased(RenderObjectProxy* obj);

		void commitChanges();

		RENDERER_MODULE_INTERFACE void getCreatedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getDestroyedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const;
		RENDERER_MODULE_INTERFACE void getModifiedEntries(const RenderObjectId*& ids, size_t& numberOfEntries) const;
		//RenderObjectProxy::RenderObjectState flags, one per modified entry
		RENDERER_MODULE_INTERFACE const uint32_t* getModifiedReasons() const;

		RENDERER_MODULE_INTERFACE mat4& getWorldMatrixForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE mat4& getWorldInverseMatrixForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE MeshIndex getMeshForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE const RenderObjectPose& getPoseForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray& getMaterialForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE AABB& getBoundsForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE uint32_t getFlagsForId(RenderObjectId id);
		RENDERER_MODULE_INTERFACE RenderData* getRenderDataForId(RenderObjectId id, size_t renderDataIndex);

		RENDERER_MODULE_INTERFACE size_t getDataIndexForRenderObjectId(RenderObjectId id) const;
		RENDERER_MODULE_INTERFACE size_t getNumberOfObjects();
		RENDERER_MODULE_INTERFACE mat4* getAllWorldMatrices();
		RENDERER_MODULE_INTERFACE mat4* getAllWorldInverseMatrices();
		RENDERER_MODULE_INTERFACE MeshIndex* getAllMeshes();
		RENDERER_MODULE_INTERFACE const RenderObjectPose* getAllPoses();
		RENDERER_MODULE_INTERFACE MaterialPerSubmeshArray* getAllMaterials();
		RENDERER_MODULE_INTERFACE AABB* getAllBounds();
		RENDERER_MODULE_INTERFACE const uint32_t* getAllFlags();
		//getVersion of the last commit that created or modified each object
		RENDERER_MODULE_INTERFACE const uint64_t* getAllChangeVersions();
		RENDERER_MODULE_INTERFACE const RenderObjectId* getAllIds();
		RENDERER_MODULE_INTERFACE RenderData* getAllRenderData(size_t renderDataIndex);
		RENDERER_MODULE_INTERFACE RenderObjectId getHighestId();

		bool hasChanges() const;
		//bumped on every commit that has created, modified or destroyed entries
		RENDERER_MODULE_INTERFACE uint64_t getVersion() const;
		//version the created/modified/destroyed lists apply on top of
		RENDERER_MODULE_INTERFACE uint64_t getDeltaBaseVersion() const;
		//bumped on every commit that created or destroyed objects or gave one another mesh. Data indices and instance offsets only change with it
		RENDERER_MODULE_INTERFACE uint64_t getLayoutVersion() const;

		RENDERER_MODULE_INTERFACE size_t acquireRenderDataIndex();
		RENDERER_MODULE_INTERFACE void freeRenderDataIndex(size_t index);
		constexpr bool isValidRenderDataIndex(size_t index) { return index != INVALID_RENDERDATA_INDEX && index < RENDEROBJECT_RENDERDATA_BUCKETS_COUNT; }

		//once after every commit
		JobHandle issueTransformAndBoundsUpdateJobs(JobSystem& pool);

	private:
		enum class RenderObjectPropertyIndex
		{
			Id,
			Transform,
			Transform_Inverse,
			Bounds,
			Mesh,
			Pose,
			Material,
			Flags,
			ChangeVersion,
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
			const PoseSlotManager* poseSlotMngr;
			const size_t* dataIndices;
			size_t entryCount;
			const MeshIndex* meshes;
			const RenderObjectPose* poses;
			const mat4* transforms;
			mat4* transformsInv;
			AABB* bounds;
		};

		typedef TightlyPackedArray<RenderObjectId, mat4, mat4, AABB, MeshIndex, RenderObjectPose, MaterialPerSubmeshArray, uint32_t, uint64_t, RenderData, RenderData, RenderData, RenderData, RenderData, RenderData> RenderObjectContainer;
		static const size_t PEROBJECTDATA_GROW_COUNT;

		void renderObjectChanged(RenderObjectProxy* obj);
		void addToChangedListIfNotAdded(RenderObjectProxy* obj);

		RenderObjectId createRenderObjectEntry(RenderObjectProxy* proxy);
		void replicateChanges(RenderObjectProxy* src, size_t destinationIndex);
		RenderObjectPose findPose(const RenderObjectProxy& proxy) const;
		void fillMaterials(const Vector<RCObjectPtr<Material>>& src, MaterialPerSubmeshArray& dst);
		void findObjectsWithPoseSlot();
		void findOutdatedObjects();

		GfxApiHandle m_gfx;
		MeshManager& m_meshMngr;
		MaterialManager& m_matMngr;
		const PoseSlotManager& m_poseSlotMngr;

		Vector<RenderObjectId> m_createdEntries;
		Vector<RenderObjectId> m_modifiedEntries;
		Vector<uint32_t> m_modifiedReasons;
		Vector<RenderObjectId> m_destroyedEntries;
		ChangeVersion m_version;
		uint64_t m_layoutVersion;

		RenderObjectContainer m_renderObjects;
		
		Vector<RenderObjectId> m_objectsWithPoseSlot;
		Vector<size_t> m_outdatedObjects; //data indices of the ones whose bounds and inverse matrix are calculated this frame
		uint64_t m_lastPoseVersion; //the bounds follow the poses up to this one
		Vector<UpdateBoundsItem> m_updateBoundsJobItems;

		Vector<RenderObjectProxy*> m_changedRenderObjects;
		bool m_freeRenderDataIndices[RENDEROBJECT_RENDERDATA_BUCKETS_COUNT];
	};
}
