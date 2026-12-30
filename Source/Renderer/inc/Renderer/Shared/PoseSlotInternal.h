#pragma once

#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Common/BubbleArray.h>
#include <Common/Vector.h>
#include <Math/Math.h>
#include <Math/AABB.h>

namespace YAPT
{
	typedef size_t PoseSlotId;
	constexpr PoseSlotId InvalidPoseSlotId = InvalidBubbleArrayIndex;

	//part of a page of SkinnedVertexMemory, offset and count in dwords
	struct SkinnedVertexRange
	{
		uint32_t page;
		uint32_t pageBufferIndex; //in the bindless buffer array
		uint32_t offset;
		uint32_t count;
	};

	struct PoseSlotMesh
	{
		static constexpr uint32_t NO_STREAM = uint32_t(-1);

		MeshIndex mesh;
		uint32_t vertexCount;
		//tightly packed streams of the whole vertex range, in dwords from the start of the page
		uint32_t positionOffset;
		uint32_t previousPositionOffset; //before the slot was skinned last
		uint32_t normalOffset;
		uint32_t tangentOffset;
	};

	//what the render thread sees of a pose slot, only changed by PoseSlotManager::commitChanges
	class PoseSlotInternal
	{
		friend class PoseSlotManager;
	public:
		PoseSlotInternal(PoseSlotId id, const SkinnedVertexRange& vertices, const Vector<PoseSlotMesh>& meshes);

		RENDERER_MODULE_INTERFACE PoseSlotId getID() const;
		RENDERER_MODULE_INTERFACE const SkinnedVertexRange& getVertexRange() const;

		RENDERER_MODULE_INTERFACE size_t getMeshCount() const;
		RENDERER_MODULE_INTERFACE const PoseSlotMesh& getMesh(size_t index) const;

		RENDERER_MODULE_INTERFACE size_t getJointCount() const;
		RENDERER_MODULE_INTERFACE const mat3x4p* getJointMatrices() const;
		RENDERER_MODULE_INTERFACE const AABB& getBounds() const;

		//PoseSlotManager::getPoseVersion of the last commit that made the slot skin again
		RENDERER_MODULE_INTERFACE uint64_t getPoseVersion() const;
		//CRenderer::getFrameIndex of the frame that skinned the slot last, truncated
		RENDERER_MODULE_INTERFACE uint32_t getSkinnedFrame() const;
		//true until something makes the slot skin again: its memory still has what was there before the slot
		RENDERER_MODULE_INTERFACE bool isFirstSkinning() const;

	private:
		PoseSlotId m_id;
		SkinnedVertexRange m_vertices;
		Vector<PoseSlotMesh> m_meshes;
		Vector<mat3x4p> m_jointMatrices;
		AABB m_bounds;
		bool m_usesMeshBounds; //until the first setPose
		uint64_t m_poseVersion;
		uint32_t m_skinnedFrame;
		bool m_isFirstSkinning;
	};
}
