#include <Animation/PoseEvaluation.h>
#include <Animation/BoundClip.h>
#include <Animation/CSkeleton.h>
#include <Animation/CSkin.h>
#include <Animation/RootMotion.h>
#include <assert.h>
#include <string.h>

namespace YAPT
{
	namespace
	{
		mat3x4p toMatrix(const BoneTransform& transform)
		{
			const quatp& q = transform.rotation;
			const vec3p& s = transform.scale;
			const vec3p& t = transform.translation;

			float x2 = q.x + q.x;
			float y2 = q.y + q.y;
			float z2 = q.z + q.z;
			float xx = q.x * x2;
			float yy = q.y * y2;
			float zz = q.z * z2;
			float xy = q.x * y2;
			float xz = q.x * z2;
			float yz = q.y * z2;
			float wx = q.w * x2;
			float wy = q.w * y2;
			float wz = q.w * z2;

			mat3x4p result;
			result.rows[0] = vec4p((1.f - yy - zz) * s.x, (xy - wz) * s.y, (xz + wy) * s.z, t.x);
			result.rows[1] = vec4p((xy + wz) * s.x, (1.f - xx - zz) * s.y, (yz - wx) * s.z, t.y);
			result.rows[2] = vec4p((xz - wy) * s.x, (yz + wx) * s.y, (1.f - xx - yy) * s.z, t.z);
			return result;
		}

		mat3x4p multiply(const mat3x4p& a, const mat3x4p& b)
		{
			mat3x4p result;
			for (int i = 0; i < 3; ++i)
			{
				const vec4p& row = a.rows[i];
				result.rows[i] = b.rows[0] * row.x + b.rows[1] * row.y + b.rows[2] * row.z;
				result.rows[i].w += row.w;
			}
			return result;
		}

		void blend(BoneTransform* pose, const BoneTransform* other, float weight, size_t boneCount)
		{
			const float rest = 1.f - weight;
			for (size_t i = 0; i < boneCount; ++i)
			{
				BoneTransform& a = pose[i];
				const BoneTransform& b = other[i];
				a.rotation = glm::normalize(a.rotation * rest + b.rotation * (glm::dot(a.rotation, b.rotation) < 0.f ? -weight : weight));
				a.translation = a.translation * rest + b.translation * weight;
				a.scale = a.scale * rest + b.scale * weight;
			}
		}
	}

	void PoseEvaluation::calculateLocalPose(const CSkeleton& skeleton, const PoseSource* sources, size_t sourceCount, BoneTransform* scratch, BoneTransform* pose)
	{
		assert(sourceCount > 0 && sources[0].weight == 1.f);
		for (size_t i = 0; i < sourceCount; ++i)
		{
			const PoseSource& source = sources[i];
			BoneTransform* target = i == 0 ? pose : scratch;
			memcpy(target, source.pose, skeleton.getBoneCount() * sizeof(BoneTransform));
			if (source.clip != nullptr)
			{
				source.clip->sample(source.time, target);
			}
			if (source.rootMotion != nullptr)
			{
				source.rootMotion->removeFrom(target, source.time, source.withTurning);
			}
			if (i > 0)
			{
				blend(pose, scratch, source.weight, skeleton.getBoneCount());
			}
		}
	}

	void PoseEvaluation::calculateBoneMatrices(const CSkeleton& skeleton, const BoneTransform* pose, mat3x4p* boneMatrices)
	{
		const uint32_t* parents = skeleton.getParents();
		size_t boneCount = skeleton.getBoneCount();
		for (size_t i = 0; i < boneCount; ++i)
		{
			mat3x4p local = toMatrix(pose[i]);
			boneMatrices[i] = parents[i] == INVALID_BONE ? local : multiply(boneMatrices[parents[i]], local);
		}
	}

	void PoseEvaluation::calculateJointMatrices(const CSkin& skin, const mat3x4p* boneMatrices, mat3x4p* jointMatrices)
	{
		const uint32_t* bones = skin.getJointBones();
		const mat3x4p* inverseBindMatrices = skin.getInverseBindMatrices();
		size_t jointCount = skin.getJointCount();
		for (size_t i = 0; i < jointCount; ++i)
		{
			jointMatrices[i] = multiply(boneMatrices[bones[i]], inverseBindMatrices[i]);
		}
	}

	//a skinned vertex is a weighted average of where its joints move it, so it is inside of the boxes that they move
	AABB PoseEvaluation::calculateBounds(const CSkin& skin, const mat3x4p* jointMatrices)
	{
		const CSkin::JointBox* boxes = skin.getJointBoxes();
		size_t jointCount = skin.getJointCount();

		AABB bounds = AABB::createEmpty();
		for (size_t i = 0; i < jointCount; ++i)
		{
			const CSkin::JointBox& box = boxes[i];
			if (box.extents.x < 0.f) continue;

			vec3 center;
			vec3 extents;
			for (int k = 0; k < 3; ++k)
			{
				const vec4p& row = jointMatrices[i].rows[k];
				center[k] = row.x * box.center.x + row.y * box.center.y + row.z * box.center.z + row.w;
				extents[k] = glm::abs(row.x) * box.extents.x + glm::abs(row.y) * box.extents.y + glm::abs(row.z) * box.extents.z;
			}
			bounds.min = glm::min(bounds.min, center - extents);
			bounds.max = glm::max(bounds.max, center + extents);
		}
		return bounds;
	}
}
