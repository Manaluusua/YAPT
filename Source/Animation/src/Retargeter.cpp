#include <Animation/Retargeter.h>
#include <Animation/CAnimationClip.h>
#include <Common/Atomic.h>
#include <Common/Logger.h>
#include <float.h>

namespace YAPT
{
	namespace
	{
		Atomic<uint64_t> s_nextId(1);

		//what a rest scale with negative factors turns, once the rest is a mirroring of all axes. That one doesn't change how rotations look
		glm::dquat getScaleRotation(const vec3p& scale)
		{
			const bool isMirrored = scale.x * scale.y * scale.z < 0.f;
			const bool x = (scale.x < 0.f) != isMirrored;
			const bool y = (scale.y < 0.f) != isMirrored;
			const bool z = (scale.z < 0.f) != isMirrored;
			if (!x && !y && !z) return glm::dquat(1.0, 0.0, 0.0, 0.0);
			return glm::dquat(0.0, x ? 0.0 : 1.0, y ? 0.0 : 1.0, z ? 0.0 : 1.0);
		}

		glm::dquat getShortestRotation(const glm::dvec3& from, const glm::dvec3& to)
		{
			const glm::dvec3 a = glm::normalize(from);
			const glm::dvec3 b = glm::normalize(to);
			const double cosine = glm::dot(a, b);
			if (cosine < -1.0 + 1e-9)
			{
				//opposite, any axis perpendicular to them will do
				const glm::dvec3 axis = glm::cross(a, glm::abs(a.x) < 0.6 ? glm::dvec3(1.0, 0.0, 0.0) : glm::dvec3(0.0, 1.0, 0.0));
				return glm::angleAxis(glm::pi<double>(), glm::normalize(axis));
			}
			return glm::normalize(glm::dquat(1.0 + cosine, glm::cross(a, b)));
		}

		bool isSameRotation(const glm::dquat& a, const glm::dquat& b)
		{
			return glm::abs(glm::dot(a, b)) > 1.0 - 1e-12;
		}
	}

	Retargeter::Retargeter(CSkeleton* source, CSkeleton* target)
		:m_id(s_nextId.fetchAdd(1)),
		m_source(source),
		m_target(target),
		m_sourceBones(calculateRestPose(*source)),
		m_targetBones(calculateRestPose(*target)),
		m_sourceLabels(labelBones(*source)),
		m_targetLabels(labelBones(*target))
	{
		setSettings(RetargetSettings());
	}

	Vector<Retargeter::Bone> Retargeter::calculateRestPose(const CSkeleton& skeleton)
	{
		Vector<Bone> bones(skeleton.getBoneCount());
		Vector<glm::dquat> orientations(bones.size());
		Vector<glm::dmat3> matrices(bones.size());
		for (size_t i = 0; i < bones.size(); ++i)
		{
			const BoneTransform& rest = skeleton.getRestPose()[i];
			Bone& bone = bones[i];
			bone.parent = skeleton.getParents()[i];
			bone.rotation = glm::normalize(glm::dquat(rest.rotation));
			bone.translation = glm::dvec3(rest.translation);
			const bool hasParent = bone.parent != INVALID_BONE;
			bone.parentOrientation = hasParent ? orientations[bone.parent] : glm::dquat(1.0, 0.0, 0.0, 0.0);
			bone.parentMatrix = hasParent ? matrices[bone.parent] : glm::dmat3(1.0);
			bone.position = (hasParent ? bones[bone.parent].position : glm::dvec3(0.0)) + bone.parentMatrix * bone.translation;

			orientations[i] = bone.parentOrientation * bone.rotation * getScaleRotation(rest.scale);
			matrices[i] = bone.parentMatrix * glm::mat3_cast(bone.rotation);
			for (int k = 0; k < 3; ++k) matrices[i][k] *= double(rest.scale[k]);
		}
		return bones;
	}

	bool Retargeter::setSettings(const RetargetSettings& settings)
	{
		const auto findBone = [](const CSkeleton& skeleton, const char* name)
		{
			const uint32_t bone = skeleton.findBone(name);
			if (bone == INVALID_BONE)
			{
				YAPT_LOG_ERROR("Skeleton %s has no bone %s for retargeting", skeleton.getName(), name);
			}
			return bone;
		};

		Vector<Override> overrides;
		for (size_t i = 0; i < settings.overrideCount; ++i)
		{
			const BoneOverride& names = settings.overrides[i];
			overrides.push_back({ findBone(*m_target, names.targetBone), names.sourceBone != nullptr ? findBone(*m_source, names.sourceBone) : INVALID_BONE });
			if (overrides.back().targetBone == INVALID_BONE || (names.sourceBone != nullptr && overrides.back().sourceBone == INVALID_BONE)) return false;
		}
		Vector<uint32_t> movingBones;
		for (size_t i = 0; i < settings.movingBoneCount; ++i)
		{
			movingBones.push_back(findBone(*m_target, settings.movingBones[i]));
			if (movingBones.back() == INVALID_BONE) return false;
		}

		matchBones(overrides);
		const double turn = settings.findTurn ? calculateTurn() : double(settings.turn);
		m_turn = glm::angleAxis(turn, glm::dvec3(0.0, 1.0, 0.0));
		alignBones();
		findMovingBones(movingBones);

		m_report.id = s_nextId.fetchAdd(1);
		m_report.matches = m_matches.data();
		m_report.matchCount = 0;
		for (const BoneMatch& match : m_matches) m_report.matchCount += match.sourceBone != INVALID_BONE;
		m_report.turn = float(turn);
		m_report.movementScale = float(calculateMovementScale());
		return true;
	}

	void Retargeter::matchBones(const Vector<Override>& overrides)
	{
		m_matches.clear();
		for (uint32_t bone = 0; bone < m_targetBones.size(); ++bone)
		{
			m_matches.push_back(findMatch(bone));
		}
		matchChain(BoneRole::SPINE);
		matchChain(BoneRole::NECK);
		for (const Override& bones : overrides)
		{
			m_matches[bones.targetBone] = { bones.sourceBone, bones.sourceBone != INVALID_BONE ? BoneMatchType::SETTINGS : BoneMatchType::NONE };
		}
		m_hips = findBone(BoneRole::HIPS, BodySide::CENTER);
	}

	BoneMatch Retargeter::findMatch(uint32_t bone) const
	{
		const BoneLabel& label = m_targetLabels[bone];
		//the same name can mean different things
		const auto canBeSame = [&](uint32_t sourceBone)
		{
			const BoneRole role = m_sourceLabels[sourceBone].role;
			return role == label.role || role == BoneRole::NONE || label.role == BoneRole::NONE;
		};

		const uint32_t sameName = m_source->findBone(m_target->getBoneName(bone));
		if (sameName != INVALID_BONE && canBeSame(sameName)) return { sameName, BoneMatchType::NAME };
		for (uint32_t i = 0; i < m_sourceLabels.size(); ++i)
		{
			const BoneLabel& other = m_sourceLabels[i];
			if (other.name == label.name && other.side == label.side && other.number == label.number && canBeSame(i)) return { i, BoneMatchType::SIMILAR_NAME };
		}
		for (uint32_t i = 0; label.role != BoneRole::NONE && i < m_sourceLabels.size(); ++i)
		{
			const BoneLabel& other = m_sourceLabels[i];
			const bool isFinger = label.role >= BoneRole::THUMB;
			if (other.role == label.role && other.side == label.side && (!isFinger || other.number == label.number)) return { i, BoneMatchType::ROLE };
		}
		return { INVALID_BONE, BoneMatchType::NONE };
	}

	void Retargeter::matchChain(BoneRole role)
	{
		const auto getChain = [role](const Vector<BoneLabel>& labels)
		{
			Vector<uint32_t> chain;
			for (uint32_t i = 0; i < labels.size(); ++i)
			{
				if (labels[i].role == role) chain.push_back(i);
			}
			return chain;
		};
		const Vector<uint32_t> source = getChain(m_sourceLabels);
		const Vector<uint32_t> target = getChain(m_targetLabels);
		if (source.empty() || target.empty()) return;

		for (size_t i = 0; i < target.size(); ++i)
		{
			const double position = target.size() > 1 ? double(i) / double(target.size() - 1) : 1.0;
			const uint32_t bone = source[size_t(glm::round(position * double(source.size() - 1)))];
			BoneMatch& match = m_matches[target[i]];
			if (match.sourceBone != bone) match = { bone, BoneMatchType::ROLE };
		}
	}

	uint32_t Retargeter::getMatchedParent(uint32_t bone) const
	{
		uint32_t parent = m_targetBones[bone].parent;
		while (parent != INVALID_BONE && m_matches[parent].sourceBone == INVALID_BONE) parent = m_targetBones[parent].parent;
		return parent;
	}

	const BoneLabel& Retargeter::getLabel(uint32_t bone) const
	{
		const BoneLabel& label = m_targetLabels[bone];
		return label.role == BoneRole::NONE && m_matches[bone].sourceBone != INVALID_BONE ? m_sourceLabels[m_matches[bone].sourceBone] : label;
	}

	uint32_t Retargeter::findBone(BoneRole role, BodySide side) const
	{
		for (uint32_t i = 0; i < m_matches.size(); ++i)
		{
			if (m_matches[i].sourceBone == INVALID_BONE) continue;
			const BoneLabel& label = getLabel(i);
			if (label.role == role && label.side == side) return i;
		}
		return INVALID_BONE;
	}

	double Retargeter::calculateTurn() const
	{
		const uint32_t left = findBone(BoneRole::UPPER_LEG, BodySide::LEFT);
		const uint32_t right = findBone(BoneRole::UPPER_LEG, BodySide::RIGHT);
		if (left == INVALID_BONE || right == INVALID_BONE) return 0.0;

		const glm::dvec3 source = m_sourceBones[m_matches[right].sourceBone].position - m_sourceBones[m_matches[left].sourceBone].position;
		const glm::dvec3 target = m_targetBones[right].position - m_targetBones[left].position;
		//from one to the other around y, 0 when a vector is upright
		const double angle = glm::atan(source.x * -target.z + source.z * target.x, source.x * target.x + source.z * target.z);
		return glm::abs(angle) > 1e-4 ? angle : 0.0;
	}

	double Retargeter::calculateMovementScale() const
	{
		double sourceLength = 0.0;
		double targetLength = 0.0;
		for (BodySide side : { BodySide::LEFT, BodySide::RIGHT })
		{
			const uint32_t leg[] = { findBone(BoneRole::UPPER_LEG, side), findBone(BoneRole::LOWER_LEG, side), findBone(BoneRole::FOOT, side) };
			if (leg[0] == INVALID_BONE || leg[1] == INVALID_BONE || leg[2] == INVALID_BONE) continue;
			for (int i = 0; i < 2; ++i)
			{
				sourceLength += glm::distance(m_sourceBones[m_matches[leg[i]].sourceBone].position, m_sourceBones[m_matches[leg[i + 1]].sourceBone].position);
				targetLength += glm::distance(m_targetBones[leg[i]].position, m_targetBones[leg[i + 1]].position);
			}
		}
		if (sourceLength > 0.0 && targetLength > 0.0) return targetLength / sourceLength;

		if (m_hips != INVALID_BONE)
		{
			const auto getHeight = [](const Vector<Bone>& bones, uint32_t hips)
			{
				double lowest = bones[hips].position.y;
				for (const Bone& bone : bones) lowest = glm::min(lowest, bone.position.y);
				return bones[hips].position.y - lowest;
			};
			sourceLength = getHeight(m_sourceBones, m_matches[m_hips].sourceBone);
			targetLength = getHeight(m_targetBones, m_hips);
		}
		else
		{
			//the size of what belongs together
			glm::dvec3 sourceLow(DBL_MAX), sourceHigh(-DBL_MAX), targetLow(DBL_MAX), targetHigh(-DBL_MAX);
			for (size_t i = 0; i < m_matches.size(); ++i)
			{
				if (m_matches[i].sourceBone == INVALID_BONE) continue;
				const glm::dvec3& source = m_sourceBones[m_matches[i].sourceBone].position;
				const glm::dvec3& target = m_targetBones[i].position;
				sourceLow = glm::min(sourceLow, source);
				sourceHigh = glm::max(sourceHigh, source);
				targetLow = glm::min(targetLow, target);
				targetHigh = glm::max(targetHigh, target);
			}
			if (sourceLow.x <= sourceHigh.x)
			{
				sourceLength = glm::distance(sourceLow, sourceHigh);
				targetLength = glm::distance(targetLow, targetHigh);
			}
		}
		return sourceLength > 0.0 && targetLength > 0.0 ? targetLength / sourceLength : 1.0;
	}

	void Retargeter::alignBones()
	{
		m_alignments = Vector<glm::dquat>(m_targetBones.size(), glm::dquat(1.0, 0.0, 0.0, 0.0));
		for (uint32_t i = 0; i < m_targetBones.size(); ++i)
		{
			const uint32_t parent = m_targetBones[i].parent;
			const bool isMatched = m_matches[i].sourceBone != INVALID_BONE;
			if (isMatched && (keepsRestOrientation(i) || calculateAlignment(i, m_alignments[i]))) continue;
			if (parent != INVALID_BONE) m_alignments[i] = m_alignments[parent];
		}
	}

	bool Retargeter::keepsRestOrientation(uint32_t bone) const
	{
		if (m_hips != INVALID_BONE && bone != m_hips && isSameOrBelow(*m_target, m_hips, bone)) return true;
		//Feet stand on the ground and heads look ahead in every rest pose. Where these bones point depends on the proportions
		const BoneRole role = getLabel(bone).role;
		return role == BoneRole::HEAD || role == BoneRole::FOOT || role == BoneRole::TOES;
	}

	uint32_t Retargeter::findMainChild(uint32_t bone, uint32_t sourceBone) const
	{
		const BoneRole role = getLabel(bone).role;
		const auto isPreferred = [role](BoneRole child)
		{
			return (role == BoneRole::HIPS && child == BoneRole::SPINE) || (role == BoneRole::SPINE && (child == BoneRole::SPINE || child == BoneRole::NECK)) ||
				(role == BoneRole::HAND && child == BoneRole::MIDDLE_FINGER);
		};

		uint32_t best = INVALID_BONE;
		size_t bestSize = 0;
		for (uint32_t i = bone + 1; i < m_matches.size(); ++i)
		{
			if (m_matches[i].sourceBone == INVALID_BONE || getMatchedParent(i) != bone || !isSameOrBelow(*m_source, m_matches[i].sourceBone, sourceBone)) continue;
			if (isPreferred(getLabel(i).role)) return i;

			size_t size = 0;
			for (uint32_t k = i; k < m_matches.size(); ++k) size += isSameOrBelow(*m_target, k, i);
			if (size > bestSize)
			{
				best = i;
				bestSize = size;
			}
		}
		return best;
	}

	bool Retargeter::calculateAlignment(uint32_t bone, glm::dquat& alignment) const
	{
		//bones of a longer spine can have the same match
		const uint32_t sourceBone = m_matches[bone].sourceBone;
		uint32_t child = findMainChild(bone, sourceBone);
		while (child != INVALID_BONE && m_matches[child].sourceBone == sourceBone) child = findMainChild(child, sourceBone);
		if (child == INVALID_BONE) return false;

		const glm::dvec3 source = m_sourceBones[m_matches[child].sourceBone].position - m_sourceBones[sourceBone].position;
		const glm::dvec3 target = m_targetBones[child].position - m_targetBones[bone].position;
		const auto isPoint = [](const glm::dvec3& direction, const glm::dvec3& position) { return glm::length(direction) <= 1e-6 * glm::length(position); };
		if (isPoint(source, m_sourceBones[sourceBone].position) || isPoint(target, m_targetBones[bone].position)) return false;

		alignment = getShortestRotation(target, m_turn * source);
		return true;
	}

	void Retargeter::findMovingBones(const Vector<uint32_t>& movingBones)
	{
		m_moves = Vector<bool>(m_targetBones.size(), false);
		if (m_hips != INVALID_BONE)
		{
			for (uint32_t i = m_targetBones[m_hips].parent; i != INVALID_BONE; i = m_targetBones[i].parent) m_moves[i] = true;
		}
		else
		{
			//everything from the root to where the first limbs begin
			uint32_t bone = INVALID_BONE;
			uint32_t childCount = 1;
			while (childCount == 1)
			{
				uint32_t child = INVALID_BONE;
				childCount = 0;
				for (uint32_t i = 0; i < m_matches.size(); ++i)
				{
					if (m_matches[i].sourceBone == INVALID_BONE || getMatchedParent(i) != bone) continue;
					child = i;
					++childCount;
				}
				if (childCount == 1) m_moves[child] = true;
				bone = child;
			}
		}
		for (uint32_t bone : movingBones) m_moves[bone] = true;
	}

	Retargeter::Scratch Retargeter::createScratch(const CAnimationClip& clip) const
	{
		Scratch scratch;
		scratch.channelKeys.resize(clip.getChannelCount());
		scratch.sourcePose.assign(m_source->getRestPose(), m_source->getRestPose() + m_sourceBones.size());
		scratch.sourceTurns.resize(m_sourceBones.size());
		scratch.sourcePositions.resize(m_sourceBones.size());
		scratch.targetTurns.resize(m_targetBones.size());
		scratch.targetPositions.resize(m_targetBones.size());
		return scratch;
	}

	void Retargeter::findAnimatedBones(const CAnimationClip& clip, Vector<uint32_t>& rotatedBones, Vector<uint32_t>& movedBones) const
	{
		Vector<bool> rotates(m_sourceBones.size());
		Vector<bool> moves(m_sourceBones.size());
		for (size_t i = 0; i < clip.getChannelCount(); ++i)
		{
			const AnimationChannelDefinition& channel = clip.getChannel(i);
			if (channel.path == ChannelPath::ROTATION) rotates[channel.bone] = true;
			if (channel.path == ChannelPath::TRANSLATION) moves[channel.bone] = true;
		}
		//from a bone up to another one that is not included
		const auto isAnyAnimated = [this](const Vector<bool>& animated, uint32_t bone, uint32_t end)
		{
			for (; bone != INVALID_BONE && bone != end; bone = m_sourceBones[bone].parent)
			{
				if (animated[bone]) return true;
			}
			return false;
		};

		const glm::dquat identity(1.0, 0.0, 0.0, 0.0);
		for (uint32_t i = 0; i < m_targetBones.size(); ++i)
		{
			const uint32_t source = m_matches[i].sourceBone;
			if (source == INVALID_BONE) continue;

			//relative to the parent
			const uint32_t matchedParent = getMatchedParent(i);
			const uint32_t sourceParent = matchedParent != INVALID_BONE ? m_matches[matchedParent].sourceBone : INVALID_BONE;
			bool isAnimated = false;
			if (sourceParent == INVALID_BONE || isSameOrBelow(*m_source, source, sourceParent))
			{
				isAnimated = isAnyAnimated(rotates, source, sourceParent);
			}
			else
			{
				isAnimated = isAnyAnimated(rotates, source, INVALID_BONE) || isAnyAnimated(rotates, sourceParent, INVALID_BONE);
			}
			const uint32_t parent = m_targetBones[i].parent;
			if (isAnimated || !isSameRotation(m_alignments[i], parent != INVALID_BONE ? m_alignments[parent] : identity))
			{
				rotatedBones.push_back(i);
			}

			if (i == m_hips ? isAnyAnimated(moves, source, INVALID_BONE) || isAnyAnimated(rotates, m_sourceBones[source].parent, INVALID_BONE) : m_moves[i] && moves[source])
			{
				movedBones.push_back(i);
			}
		}
	}

	void Retargeter::retarget(const Vector<uint32_t>& rotatedBones, const Vector<uint32_t>& movedBones, Scratch& scratch, quatp* rotations, vec3p* translations) const
	{
		const glm::dquat noTurn(1.0, 0.0, 0.0, 0.0);
		const double movementScale = double(m_report.movementScale);
		for (size_t i = 0; i < m_sourceBones.size(); ++i)
		{
			const Bone& bone = m_sourceBones[i];
			const bool hasParent = bone.parent != INVALID_BONE;
			const glm::dquat& parentTurn = hasParent ? scratch.sourceTurns[bone.parent] : noTurn;
			const glm::dquat turn = glm::dquat(scratch.sourcePose[i].rotation) * glm::conjugate(bone.rotation);
			scratch.sourceTurns[i] = glm::normalize(parentTurn * bone.parentOrientation * turn * glm::conjugate(bone.parentOrientation));
			scratch.sourcePositions[i] = (hasParent ? scratch.sourcePositions[bone.parent] : glm::dvec3(0.0)) +
				parentTurn * (bone.parentMatrix * glm::dvec3(scratch.sourcePose[i].translation));
		}

		size_t rotatedIndex = 0;
		size_t movedIndex = 0;
		for (uint32_t i = 0; i < m_targetBones.size(); ++i)
		{
			const Bone& bone = m_targetBones[i];
			const bool hasParent = bone.parent != INVALID_BONE;
			const glm::dquat& parentTurn = hasParent ? scratch.targetTurns[bone.parent] : noTurn;
			const uint32_t source = m_matches[i].sourceBone;
			scratch.targetTurns[i] = source != INVALID_BONE ? m_turn * scratch.sourceTurns[source] * glm::conjugate(m_turn) * m_alignments[i] : parentTurn;
			if (rotatedIndex < rotatedBones.size() && rotatedBones[rotatedIndex] == i)
			{
				const glm::dquat turn = glm::conjugate(parentTurn) * scratch.targetTurns[i];
				rotations[rotatedIndex++] = quatp(glm::normalize(glm::conjugate(bone.parentOrientation) * turn * bone.parentOrientation * bone.rotation));
			}

			const glm::dvec3 parentPosition = hasParent ? scratch.targetPositions[bone.parent] : glm::dvec3(0.0);
			glm::dvec3 offset = bone.parentMatrix * bone.translation;
			if (movedIndex < movedBones.size() && movedBones[movedIndex] == i)
			{
				const Bone& sourceBone = m_sourceBones[source];
				if (i == m_hips)
				{
					const glm::dvec3 movement = m_turn * (scratch.sourcePositions[source] - sourceBone.position) * movementScale;
					offset = glm::conjugate(parentTurn) * (bone.position + movement - parentPosition);
				}
				else
				{
					const glm::dquat& sourceTurn = sourceBone.parent != INVALID_BONE ? scratch.sourceTurns[sourceBone.parent] : noTurn;
					const glm::dvec3 movement = sourceBone.parentMatrix * (glm::dvec3(scratch.sourcePose[source].translation) - sourceBone.translation);
					offset += glm::conjugate(parentTurn) * (m_turn * (sourceTurn * movement)) * movementScale;
				}
				translations[movedIndex++] = vec3p(glm::inverse(bone.parentMatrix) * offset);
			}
			scratch.targetPositions[i] = parentPosition + parentTurn * offset;
		}
	}
}
