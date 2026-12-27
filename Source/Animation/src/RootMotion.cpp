#include <Animation/RootMotion.h>
#include <Animation/BoundClip.h>
#include <Animation/CSkeleton.h>
#include <algorithm>

namespace YAPT
{
	namespace
	{
		//less than that is rounding, relative to the distance from the origin and in radians. It would look like a scene change in every frame
		constexpr double MIN_MOVEMENT = 1e-5;
		constexpr double MIN_ANGLE = 1e-4;

		void rotate(double angle, double& x, double& z)
		{
			double s = glm::sin(angle);
			double c = glm::cos(angle);
			double rotatedX = x * c + z * s;
			z = z * c - x * s;
			x = rotatedX;
		}

		//of the parent that the last bone has, in model space
		void calculateParentTransform(const std::vector<uint32_t>& bones, const BoneTransform* pose, glm::dmat3& linear, glm::dvec3& origin)
		{
			linear = glm::dmat3(1.0);
			origin = glm::dvec3(0.0);
			for (size_t i = 0; i + 1 < bones.size(); ++i)
			{
				const BoneTransform& transform = pose[bones[i]];
				origin += linear * glm::dvec3(transform.translation);
				linear = linear * glm::mat3_cast(glm::dquat(transform.rotation));
				for (int k = 0; k < 3; ++k) linear[k] *= double(transform.scale[k]);
			}
		}

		//replaces changes that are only rounding by the first value
		void removeNoise(std::vector<GroundMotion>& samples, double GroundMotion::* value, double tolerance)
		{
			auto isLess = [value](const GroundMotion& a, const GroundMotion& b) { return a.*value < b.*value; };
			auto range = std::minmax_element(samples.begin(), samples.end(), isLess);
			if ((*range.second).*value - (*range.first).*value > tolerance) return;

			double first = samples[0].*value;
			for (GroundMotion& sample : samples) sample.*value = first;
		}
	}

	GroundMotion operator*(const GroundMotion& a, const GroundMotion& b)
	{
		GroundMotion result = b;
		rotate(a.angle, result.x, result.z);
		result.x += a.x;
		result.z += a.z;
		result.angle += a.angle;
		return result;
	}

	GroundMotion invert(const GroundMotion& motion)
	{
		return getDifference(motion, GroundMotion());
	}

	GroundMotion getDifference(const GroundMotion& from, const GroundMotion& to)
	{
		GroundMotion result;
		result.x = to.x - from.x;
		result.z = to.z - from.z;
		result.angle = to.angle - from.angle;
		rotate(-from.angle, result.x, result.z);
		return result;
	}

	GroundMotion repeat(const GroundMotion& motion, double count)
	{
		//the translations are a geometric series of rotations
		double half = 0.5 * motion.angle;
		GroundMotion result = motion;
		double length = count;
		if (glm::abs(glm::sin(half)) > 1e-9)
		{
			length = glm::sin(count * half) / glm::sin(half);
			rotate((count - 1.0) * half, result.x, result.z);
		}
		result.x *= length;
		result.z *= length;
		result.angle *= count;
		return result;
	}

	GroundMotion mix(const GroundMotion& a, const GroundMotion& b, double weight)
	{
		GroundMotion result;
		result.x = a.x + (b.x - a.x) * weight;
		result.z = a.z + (b.z - a.z) * weight;
		result.angle = a.angle + (b.angle - a.angle) * weight;
		return result;
	}

	RootMotionTrack::RootMotionTrack(const BoundClip& clip, const CSkeleton& skeleton, uint32_t bone)
		:m_samplesPerSecond(clip.getSamplesPerSecond()),
		m_samples(clip.getSampleCount())
	{
		for (uint32_t i = bone; i != INVALID_BONE; i = skeleton.getParents()[i])
		{
			m_bones.push_back(i);
		}
		std::reverse(m_bones.begin(), m_bones.end());

		std::vector<BoneTransform> pose(skeleton.getRestPose(), skeleton.getRestPose() + skeleton.getBoneCount());
		glm::dmat3 fromStart(1.0);
		double distance = 0.0;
		for (size_t i = 0; i < m_samples.size(); ++i)
		{
			clip.sample(m_samplesPerSecond > 0.0 ? double(i) / m_samplesPerSecond : 0.0, pose.data());

			glm::dmat3 linear;
			glm::dvec3 origin;
			calculateParentTransform(m_bones, pose.data(), linear, origin);
			const glm::dvec3 position = origin + linear * glm::dvec3(pose[bone].translation);
			m_samples[i].x = position.x;
			m_samples[i].z = position.z;
			distance = glm::max(distance, glm::length(position));

			//the part of the rotation since the first sample that is around the up axis
			linear = linear * glm::mat3_cast(glm::dquat(pose[bone].rotation));
			if (i == 0)
			{
				fromStart = glm::inverse(linear);
				continue;
			}
			glm::dmat3 turn = linear * fromStart;
			for (int k = 0; k < 3; ++k) turn[k] = glm::normalize(turn[k]);
			const glm::dquat rotation = glm::quat_cast(turn);
			double previous = m_samples[i - 1].angle;
			//there is no such part when the up axis points down
			if (rotation.w * rotation.w + rotation.y * rotation.y < 1e-6)
			{
				m_samples[i].angle = previous;
				continue;
			}
			double angle = 2.0 * glm::atan(rotation.y, rotation.w);
			m_samples[i].angle = angle + glm::two_pi<double>() * glm::round((previous - angle) / glm::two_pi<double>());
		}

		removeNoise(m_samples, &GroundMotion::x, distance * MIN_MOVEMENT);
		removeNoise(m_samples, &GroundMotion::z, distance * MIN_MOVEMENT);
		removeNoise(m_samples, &GroundMotion::angle, MIN_ANGLE);
	}

	GroundMotion RootMotionTrack::sample(double time, bool withTurning) const
	{
		size_t last = m_samples.size() - 1;
		double position = time * m_samplesPerSecond;
		size_t first = glm::min(size_t(position), last > 0 ? last - 1 : 0);
		GroundMotion result = mix(m_samples[first], m_samples[glm::min(first + 1, last)], glm::min(position - double(first), 1.0));

		//from the start to here: undo the start, turn, move
		GroundMotion start = m_samples[0];
		if (withTurning)
		{
			rotate(result.angle, start.x, start.z);
		}
		else
		{
			result.angle = 0.0;
		}
		result.x -= start.x;
		result.z -= start.z;
		return result;
	}

	void RootMotionTrack::removeFrom(BoneTransform* pose, double time, bool withTurning) const
	{
		const GroundMotion motion = sample(time, withTurning);
		glm::dmat3 linear;
		glm::dvec3 origin;
		calculateParentTransform(m_bones, pose, linear, origin);
		const glm::dmat3 toParent = glm::inverse(linear);

		BoneTransform& bone = pose[m_bones.back()];
		const glm::dvec3 position = origin + linear * glm::dvec3(bone.translation);
		GroundMotion moved;
		moved.x = position.x;
		moved.z = position.z;
		moved = getDifference(motion, moved);
		bone.translation += vec3p(toParent * glm::dvec3(moved.x - position.x, 0.0, moved.z - position.z));

		if (motion.angle != 0.0)
		{
			//seen from a parent that mirrors, the turn goes the other way
			const double angle = glm::determinant(linear) < 0.0 ? motion.angle : -motion.angle;
			const glm::dvec3 axis = glm::normalize(toParent * glm::dvec3(0.0, 1.0, 0.0));
			bone.rotation = glm::normalize(quatp(glm::angleAxis(angle, axis)) * bone.rotation);
		}
	}
}
