#pragma once

#include <Animation/BoneLabels.h>
#include <Animation/CSkeleton.h>
#include <Animation/Retargeting.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>

namespace YAPT
{
	class CAnimationClip;

	/**
		How clips of one skeleton (the source) play on another one (the target): which bones belong together and how the rest poses differ.
		All matched bones turn like in the source, in model space, and point where the bones of the source point. The hips move like
		in the source, scaled by the length of the legs.
	*/
	class Retargeter
	{
	public:
		Retargeter(CSkeleton* source, CSkeleton* target);

		bool isFor(const CSkeleton& source, const CSkeleton& target) const { return m_source->isEqual(source) && m_target->isEqual(target); }
		//false and a logged error when a skeleton doesn't have a bone, then nothing changes
		bool setSettings(const RetargetSettings& settings);

		uint64_t getId() const { return m_id; }
		uint64_t getVersion() const { return m_report.id; }
		const RetargetReport& getReport() const { return m_report; }

		//what the conversion of one clip needs, so that it allocates nothing
		struct Scratch
		{
			Vector<size_t> channelKeys;
			Vector<BoneTransform> sourcePose;
			Vector<glm::dquat> sourceTurns; //since the rest pose, in model space
			Vector<glm::dvec3> sourcePositions;
			Vector<glm::dquat> targetTurns;
			Vector<glm::dvec3> targetPositions;
		};
		Scratch createScratch(const CAnimationClip& clip) const;

		//the bones of the target that don't keep their rest transform, in ascending order
		void findAnimatedBones(const CAnimationClip& clip, Vector<uint32_t>& rotatedBones, Vector<uint32_t>& movedBones) const;
		//one time, for these bones. In a job, scratch.sourcePose has the pose of the source
		void retarget(const Vector<uint32_t>& rotatedBones, const Vector<uint32_t>& movedBones, Scratch& scratch, quatp* rotations, vec3p* translations) const;

	private:
		//in the rest pose
		struct Bone
		{
			uint32_t parent;
			glm::dquat rotation; //relative to the parent
			glm::dvec3 translation;
			glm::dquat parentOrientation; //in model space, without scale and mirroring
			glm::dmat3 parentMatrix; //with them
			glm::dvec3 position; //in model space
		};

		struct Override
		{
			uint32_t targetBone;
			uint32_t sourceBone;
		};

		static Vector<Bone> calculateRestPose(const CSkeleton& skeleton);

		void matchBones(const Vector<Override>& overrides);
		BoneMatch findMatch(uint32_t bone) const;
		void matchChain(BoneRole role);
		uint32_t getMatchedParent(uint32_t bone) const;
		//of a matched bone: from its name, or from the one that it is matched to
		const BoneLabel& getLabel(uint32_t bone) const;
		uint32_t findBone(BoneRole role, BodySide side) const;

		double calculateTurn() const;
		double calculateMovementScale() const;
		void alignBones();
		bool keepsRestOrientation(uint32_t bone) const;
		//the one that a bone points to
		uint32_t findMainChild(uint32_t bone, uint32_t sourceBone) const;
		bool calculateAlignment(uint32_t bone, glm::dquat& alignment) const;
		void findMovingBones(const Vector<uint32_t>& movingBones);

		uint64_t m_id;
		RCObjectPtr<CSkeleton> m_source;
		RCObjectPtr<CSkeleton> m_target;
		Vector<Bone> m_sourceBones;
		Vector<Bone> m_targetBones;
		Vector<BoneLabel> m_sourceLabels;
		Vector<BoneLabel> m_targetLabels;

		Vector<BoneMatch> m_matches;
		RetargetReport m_report;
		glm::dquat m_turn; //of the source, to face the same way
		Vector<glm::dquat> m_alignments; //from the rest pose to the one that points like the turned source in its rest pose
		uint32_t m_hips; //INVALID_BONE when they are not known
		Vector<bool> m_moves; //relative to the parent. The hips follow the ones of the source instead
	};
}
