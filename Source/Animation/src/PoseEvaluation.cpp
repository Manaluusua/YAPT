#include <Animation/PoseEvaluation.h>
#include <Animation/BoundClip.h>
#include <Animation/CBoneMask.h>
#include <Animation/CSkeleton.h>
#include <Animation/CSkin.h>
#include <Animation/RootMotion.h>
#include <assert.h>
#include <string.h>

namespace YAPT
{
	namespace
	{
		//weights are added up in single precision, more than this counts as 1
		constexpr float FULL_WEIGHT = 0.999999f;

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

		quatp blend(const quatp& a, const quatp& b, float weight)
		{
			return glm::normalize(a * (1.f - weight) + b * (glm::dot(a, b) < 0.f ? -weight : weight));
		}

		void addSource(const CSkeleton& skeleton, const PoseSource& source, BoneTransform* scratch, LayerBone* bones)
		{
			const size_t boneCount = skeleton.getBoneCount();
			if (source.snapshot != nullptr)
			{
				for (size_t i = 0; i < boneCount; ++i)
				{
					const LayerBone& bone = source.snapshot[i];
					bones[i].addRotation(bone.transform.rotation, bone.weights.x * source.weight);
					bones[i].addTranslation(bone.transform.translation, bone.weights.y * source.weight);
					bones[i].addScale(bone.transform.scale, bone.weights.z * source.weight);
				}
				return;
			}
			if (source.rootMotion == nullptr)
			{
				source.clip->addTo(bones, source.time, source.weight);
				return;
			}

			//only the base layer has root motion, and it is on top of the rest pose
			memcpy(scratch, skeleton.getRestPose(), boneCount * sizeof(BoneTransform));
			source.clip->sample(source.time, scratch);
			source.rootMotion->removeFrom(scratch, source.time, source.withTurning);
			for (size_t i = 0; i < boneCount; ++i)
			{
				bones[i].addRotation(scratch[i].rotation, source.weight);
				bones[i].addTranslation(scratch[i].translation, source.weight);
				bones[i].addScale(scratch[i].scale, source.weight);
			}
		}

		void finishAverage(LayerBone* bones, size_t boneCount)
		{
			for (size_t i = 0; i < boneCount; ++i)
			{
				LayerBone& bone = bones[i];
				if (bone.weights.x > 0.f) bone.transform.rotation = glm::normalize(bone.transform.rotation);
				if (bone.weights.y > 0.f) bone.transform.translation /= bone.weights.y;
				if (bone.weights.z > 0.f) bone.transform.scale /= bone.weights.z;
			}
		}

		void applyLayer(const LayerBone* bones, float layerWeight, const PoseStep& step, BoneTransform* pose, size_t boneCount)
		{
			const float* mask = step.mask != nullptr ? step.mask->getWeights() : nullptr;
			const quatp identity(1.f, 0.f, 0.f, 0.f);
			for (size_t i = 0; i < boneCount; ++i)
			{
				const BoneTransform& bone = bones[i].transform;
				const vec3p weights = bones[i].weights * (mask != nullptr ? mask[i] * layerWeight : layerWeight);
				BoneTransform& result = pose[i];
				if (step.mode == LayerMode::ADDITIVE)
				{
					if (weights.x > 0.f) result.rotation = glm::normalize(result.rotation * (weights.x > FULL_WEIGHT ? bone.rotation : blend(identity, bone.rotation, weights.x)));
					if (weights.y > 0.f) result.translation += bone.translation * weights.y;
					if (weights.z > 0.f) result.scale += bone.scale * weights.z;
				}
				else
				{
					if (weights.x > 0.f) result.rotation = weights.x > FULL_WEIGHT ? bone.rotation : blend(result.rotation, bone.rotation, weights.x);
					if (weights.y > 0.f) result.translation = weights.y > FULL_WEIGHT ? bone.translation : glm::mix(result.translation, bone.translation, weights.y);
					if (weights.z > 0.f) result.scale = weights.z > FULL_WEIGHT ? bone.scale : glm::mix(result.scale, bone.scale, weights.z);
				}
			}
		}
	}

	void PoseRecipe::append(const PoseRecipe& other)
	{
		sources.insert(sources.end(), other.sources.begin(), other.sources.end());
		steps.insert(steps.end(), other.steps.begin(), other.steps.end());
	}

	void PoseRecipe::clear()
	{
		sources.clear();
		steps.clear();
	}

	void PoseEvaluation::calculateLocalPose(const CSkeleton& skeleton, const PoseSource* sources, const PoseStep* steps, size_t stepCount, const Scratch& scratch, BoneTransform* pose)
	{
		const size_t boneCount = skeleton.getBoneCount();
		memcpy(pose, skeleton.getRestPose(), boneCount * sizeof(BoneTransform));
		for (size_t i = 0; i < stepCount; ++i)
		{
			const PoseStep& step = steps[i];
			const PoseSource* source = sources;
			sources += step.sourceCount;

			const bool isSingle = step.sourceCount == 1;
			if (isSingle && source->clip != nullptr && source->weight == 1.f && step.mode == LayerMode::OVERRIDE && step.mask == nullptr && step.snapshot == nullptr)
			{
				source->clip->sample(source->time, pose);
				if (source->rootMotion != nullptr)
				{
					source->rootMotion->removeFrom(pose, source->time, source->withTurning);
				}
				continue;
			}

			const LayerBone* bones = scratch.layer;
			float weight = 1.f;
			if (isSingle && source->snapshot != nullptr)
			{
				bones = source->snapshot;
				weight = source->weight;
			}
			else
			{
				memset(scratch.layer, 0, boneCount * sizeof(LayerBone));
				for (; source != sources; ++source)
				{
					addSource(skeleton, *source, scratch.pose, scratch.layer);
				}
				finishAverage(scratch.layer, boneCount);
			}

			if (step.snapshot == nullptr)
			{
				applyLayer(bones, weight, step, pose, boneCount);
				continue;
			}
			for (size_t k = 0; k < boneCount; ++k)
			{
				step.snapshot[k] = { bones[k].transform, bones[k].weights * weight };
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
