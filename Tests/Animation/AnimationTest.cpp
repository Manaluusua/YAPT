//Plays clips on skeletons that are made in code and compares the joint matrices and bounds with values that are known or calculated here
//in double precision. Prints one line per test and exits with 0 when all of them pass. Release builds also print how long a pose takes.

#include <Animation/AnimationClip.h>
#include <Animation/AnimationSystem.h>
#include <Animation/Animator.h>
#include <Animation/BoneMask.h>
#include <Animation/Retargeting.h>
#include <Animation/Skeleton.h>
#include <Animation/Skin.h>
#include <Animation/SkinningGroup.h>
#include <Common/JobSystem.h>
#include <Common/RCObjectPtr.h>
#include <Common/Vector.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <utility>

using namespace YAPT;

namespace
{
	constexpr size_t MAX_ERRORS_PRINTED = 10;

	template<typename T>
	RCObjectPtr<T> own(T* object)
	{
		RCObjectPtr<T> result(object);
		if (object != nullptr) object->Release();
		return result;
	}

	class Random
	{
	public:
		explicit Random(uint32_t seed) :m_engine(seed) {}

		float range(float low, float high) { return low + (high - low) * float(m_engine() & 0xFFFFFF) / float(0x1000000); }
		size_t index(size_t count) { return m_engine() % count; }
		vec3p vector(float low, float high)
		{
			float x = range(low, high);
			float y = range(low, high);
			return vec3p(x, y, range(low, high));
		}
		quatp rotation()
		{
			vec3p axis = vector(-1.f, 1.f);
			return glm::normalize(quatp(range(-1.f, 1.f), axis.x, axis.y, axis.z + 2.f));
		}

	private:
		std::mt19937 m_engine;
	};

	//row major, affine
	struct Matrix
	{
		double m[3][4];
	};

	Matrix multiply(const Matrix& a, const Matrix& b)
	{
		Matrix result;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				result.m[r][c] = a.m[r][0] * b.m[0][c] + a.m[r][1] * b.m[1][c] + a.m[r][2] * b.m[2][c] + (c == 3 ? a.m[r][3] : 0.0);
			}
		}
		return result;
	}

	Matrix toMatrix(const BoneTransform& transform)
	{
		double x = transform.rotation.x, y = transform.rotation.y, z = transform.rotation.z, w = transform.rotation.w;
		double scale = 2.0 / (x * x + y * y + z * z + w * w);
		double rotation[3][3] =
		{
			{ 1.0 - scale * (y * y + z * z), scale * (x * y - w * z), scale * (x * z + w * y) },
			{ scale * (x * y + w * z), 1.0 - scale * (x * x + z * z), scale * (y * z - w * x) },
			{ scale * (x * z - w * y), scale * (y * z + w * x), 1.0 - scale * (x * x + y * y) }
		};
		Matrix result;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 3; ++c) result.m[r][c] = rotation[r][c] * transform.scale[c];
			result.m[r][3] = transform.translation[r];
		}
		return result;
	}

	Matrix toMatrix(const mat3x4p& matrix)
	{
		Matrix result;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c) result.m[r][c] = matrix.rows[r][c];
		}
		return result;
	}

	//what a character does with a root motion
	Matrix toMatrix(const RootMotion& motion)
	{
		double c = std::cos(double(motion.turn));
		double s = std::sin(double(motion.turn));
		return { { { c, 0.0, s, motion.translation.x }, { 0.0, 1.0, 0.0, motion.translation.y }, { -s, 0.0, c, motion.translation.z } } };
	}

	const Matrix IDENTITY = { { { 1.0, 0.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0, 0.0 }, { 0.0, 0.0, 1.0, 0.0 } } };

	Matrix toMatrix(const mat4p& matrix)
	{
		Matrix result;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c) result.m[r][c] = matrix[c][r];
		}
		return result;
	}

	double getDifference(const Matrix& expected, const Matrix& actual)
	{
		double largest = 1.0;
		double difference = 0.0;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				largest = std::max(largest, std::abs(expected.m[r][c]));
				difference = std::max(difference, std::abs(expected.m[r][c] - actual.m[r][c]));
			}
		}
		return difference / largest;
	}

	double getDifference(const Matrix& expected, const mat3x4p& actual)
	{
		return getDifference(expected, toMatrix(actual));
	}

	double getDifference(const Vector<mat3x4p>& a, const Vector<mat3x4p>& b)
	{
		double difference = a.size() == b.size() ? 0.0 : 1e30;
		for (size_t i = 0; i < a.size() && i < b.size(); ++i) difference = std::max(difference, getDifference(toMatrix(a[i]), b[i]));
		return difference;
	}

	BoneTransform makeTransform(const vec3p& translation, const quatp& rotation = quatp(1.f, 0.f, 0.f, 0.f), const vec3p& scale = vec3p(1.f))
	{
		return { rotation, translation, scale };
	}

	quatp rotateZ(float degrees)
	{
		return glm::angleAxis(glm::radians(degrees), vec3p(0.f, 0.f, 1.f));
	}

	RCObjectPtr<Skeleton> makeSkeleton(const Vector<uint32_t>& parents, const Vector<BoneTransform>& rest, const char* prefix = "bone")
	{
		Vector<std::string> names;
		Vector<BoneDefinition> bones;
		for (size_t i = 0; i < parents.size(); ++i) names.push_back(prefix + std::to_string(i));
		for (size_t i = 0; i < parents.size(); ++i) bones.push_back({ names[i].c_str(), parents[i], rest[i] });
		return own(createSkeleton("test", bones.data(), bones.size()));
	}

	//one joint per bone
	RCObjectPtr<Skin> makeSkin(Skeleton* skeleton, const mat4p* inverseBindMatrices = nullptr)
	{
		Vector<uint32_t> joints;
		for (size_t i = 0; i < skeleton->getBoneCount(); ++i) joints.push_back(uint32_t(i));
		return own(createSkin(skeleton, joints.data(), inverseBindMatrices, joints.size()));
	}

	class ClipBuilder
	{
	public:
		void add(uint32_t bone, ChannelPath path, ChannelInterpolation interpolation, const Vector<float>& times, const Vector<float>& values)
		{
			m_channels.push_back({ bone, path, interpolation, times, values });
		}

		RCObjectPtr<AnimationClip> create(Skeleton* skeleton, float duration, const char* name = "clip") const
		{
			Vector<AnimationChannelDefinition> definitions;
			for (const Channel& channel : m_channels)
			{
				definitions.push_back({ channel.bone, channel.path, channel.interpolation, channel.times.data(), channel.values.data(), channel.times.size() });
			}
			return own(createAnimationClip(name, skeleton, definitions.data(), definitions.size(), duration));
		}

	private:
		struct Channel
		{
			uint32_t bone;
			ChannelPath path;
			ChannelInterpolation interpolation;
			Vector<float> times;
			Vector<float> values;
		};
		Vector<Channel> m_channels;
	};

	void append(Vector<float>& values, const vec3p& v) { for (float value : { v.x, v.y, v.z }) values.push_back(value); }
	void append(Vector<float>& values, const quatp& q) { for (float value : { q.x, q.y, q.z, q.w }) values.push_back(value); }

	PlaySettings makeSettings(bool loop, float speed = 1.f, float startTime = 0.f, float fadeDuration = 0.f)
	{
		PlaySettings settings;
		settings.loop = loop;
		settings.speed = speed;
		settings.startTime = startTime;
		settings.fadeDuration = fadeDuration;
		return settings;
	}

	glm::dvec3 getPosition(const mat3x4p& matrix)
	{
		return glm::dvec3(matrix.rows[0].w, matrix.rows[1].w, matrix.rows[2].w);
	}

	//without scale
	glm::dmat3 getOrientation(const mat3x4p& matrix)
	{
		glm::dmat3 result;
		for (int c = 0; c < 3; ++c) result[c] = glm::normalize(glm::dvec3(matrix.rows[0][c], matrix.rows[1][c], matrix.rows[2][c]));
		return result;
	}

	double getDifference(const glm::dmat3& a, const glm::dmat3& b)
	{
		double difference = 0.0;
		for (int c = 0; c < 3; ++c) difference = glm::max(difference, glm::length(a[c] - b[c]));
		return difference;
	}

	//how a rig calls the bones of a body, nullptr for those that it doesn't have
	struct Naming
	{
		const char* name;
		const char* hips;
		Vector<const char*> spine;
		Vector<const char*> neck;
		const char* head;
		//shoulder, upper arm, forearm, hand, thumb, middle finger, upper leg, lower leg, foot, toes
		Vector<const char*> left;
		Vector<const char*> right;
		Vector<const char*> others; //below the hips, for no part of the body
	};

	const Naming MIXAMO = { "Mixamo", "mixamorig:Hips", { "mixamorig:Spine", "mixamorig:Spine1", "mixamorig:Spine2" }, { "mixamorig:Neck" }, "mixamorig:Head",
		{ "mixamorig:LeftShoulder", "mixamorig:LeftArm", "mixamorig:LeftForeArm", "mixamorig:LeftHand", "mixamorig:LeftHandThumb1", "mixamorig:LeftHandMiddle1",
			"mixamorig:LeftUpLeg", "mixamorig:LeftLeg", "mixamorig:LeftFoot", "mixamorig:LeftToeBase" },
		{ "mixamorig:RightShoulder", "mixamorig:RightArm", "mixamorig:RightForeArm", "mixamorig:RightHand", "mixamorig:RightHandThumb1", "mixamorig:RightHandMiddle1",
			"mixamorig:RightUpLeg", "mixamorig:RightLeg", "mixamorig:RightFoot", "mixamorig:RightToeBase" },
		{ "mixamorig:HeadTop_End", "mixamorig:LeftToe_End", "mixamorig:LeftHandMiddle4" } };
	const Naming UNREAL = { "Unreal", "pelvis", { "spine_01", "spine_02", "spine_03", "spine_04", "spine_05" }, { "neck_01", "neck_02" }, "head",
		{ "clavicle_l", "upperarm_l", "lowerarm_l", "hand_l", "thumb_01_l", "middle_01_l", "thigh_l", "calf_l", "foot_l", "ball_l" },
		{ "clavicle_r", "upperarm_r", "lowerarm_r", "hand_r", "thumb_01_r", "middle_01_r", "thigh_r", "calf_r", "foot_r", "ball_r" },
		{ "upperarm_twist_01_l", "ik_foot_root", "ik_hand_gun", "middle_metacarpal_l", "thigh_correctiveRoot_l" } };
	const Naming NAMINGS[] =
	{
		MIXAMO,
		UNREAL,
		{ "Blender", "Hips", { "Spine", "Chest" }, { "Neck" }, "Head",
			{ "Shoulder.L", "UpperArm.L", "LowerArm.L", "Hand.L", "Thumb1.L", "Middle1.L", "UpperLeg.L", "LowerLeg.L", "Foot.L", "Toe.L" },
			{ "Shoulder.R", "UpperArm.R", "LowerArm.R", "Hand.R", "Thumb1.R", "Middle1.R", "UpperLeg.R", "LowerLeg.R", "Foot.R", "Toe.R" }, { "Tail.001" } },
		{ "Rigify", "DEF-spine", { "DEF-spine.001", "DEF-spine.002", "DEF-spine.003" }, { "DEF-spine.004", "DEF-spine.005" }, "DEF-spine.006",
			{ "DEF-shoulder.L", "DEF-upper_arm.L", "DEF-forearm.L", "DEF-hand.L", "DEF-thumb.01.L", "DEF-f_middle.01.L", "DEF-thigh.L", "DEF-shin.L", "DEF-foot.L", "DEF-toe.L" },
			{ "DEF-shoulder.R", "DEF-upper_arm.R", "DEF-forearm.R", "DEF-hand.R", "DEF-thumb.01.R", "DEF-f_middle.01.R", "DEF-thigh.R", "DEF-shin.R", "DEF-foot.R", "DEF-toe.R" },
			{ "DEF-pelvis.L", "DEF-pelvis.R" } },
		{ "VRM", "J_Bip_C_Hips", { "J_Bip_C_Spine", "J_Bip_C_Chest", "J_Bip_C_UpperChest" }, { "J_Bip_C_Neck" }, "J_Bip_C_Head",
			{ "J_Bip_L_Shoulder", "J_Bip_L_UpperArm", "J_Bip_L_LowerArm", "J_Bip_L_Hand", "J_Bip_L_Thumb1", "J_Bip_L_Middle1", "J_Bip_L_UpperLeg", "J_Bip_L_LowerLeg", "J_Bip_L_Foot", "J_Bip_L_ToeBase" },
			{ "J_Bip_R_Shoulder", "J_Bip_R_UpperArm", "J_Bip_R_LowerArm", "J_Bip_R_Hand", "J_Bip_R_Thumb1", "J_Bip_R_Middle1", "J_Bip_R_UpperLeg", "J_Bip_R_LowerLeg", "J_Bip_R_Foot", "J_Bip_R_ToeBase" },
			{ "J_Sec_Hair1_01" } },
		{ "Biped", "Bip001 Pelvis", { "Bip001 Spine", "Bip001 Spine1" }, { "Bip001 Neck" }, "Bip001 Head",
			{ "Bip001 L Clavicle", "Bip001 L UpperArm", "Bip001 L Forearm", "Bip001 L Hand", nullptr, nullptr, "Bip001 L Thigh", "Bip001 L Calf", "Bip001 L Foot", "Bip001 L Toe0" },
			{ "Bip001 R Clavicle", "Bip001 R UpperArm", "Bip001 R Forearm", "Bip001 R Hand", nullptr, nullptr, "Bip001 R Thigh", "Bip001 R Calf", "Bip001 R Foot", "Bip001 R Toe0" }, {} },
		{ "joints", "Pelvis", { "Spine1", "Spine2", "Spine3" }, { "Neck" }, "Head",
			{ "L_Collar", "L_Shoulder", "L_Elbow", "L_Wrist", nullptr, nullptr, "L_Hip", "L_Knee", "L_Ankle", "L_Foot" },
			{ "R_Collar", "R_Shoulder", "R_Elbow", "R_Wrist", nullptr, nullptr, "R_Hip", "R_Knee", "R_Ankle", "R_Foot" }, {} },
		{ "lower case", "hips", { "spine", "spine1", "spine2", "spine3" }, { "neck" }, "head",
			{ "leftshoulder", "leftarm", "leftforearm", "lefthand", "lefthandthumb1", "lefthandmiddle1", "leftupleg", "leftleg", "leftfoot", "lefttoebase" },
			{ "rightshoulder", "rightarm", "rightforearm", "righthand", "righthandthumb1", "righthandmiddle1", "rightupleg", "rightleg", "rightfoot", "righttoebase" },
			{ "leftcollarbone", "abdomen" } },
		{ "CesiumMan", "Skeleton_torso_joint_1", { "Skeleton_torso_joint_2", "torso_joint_3" }, { "Skeleton_neck_joint_1" }, "Skeleton_neck_joint_2",
			{ nullptr, "Skeleton_arm_joint_L__4_", "Skeleton_arm_joint_L__3_", "Skeleton_arm_joint_L__2_", nullptr, nullptr, "leg_joint_L_1", "leg_joint_L_2", "leg_joint_L_3", "leg_joint_L_5" },
			{ nullptr, "Skeleton_arm_joint_R", "Skeleton_arm_joint_R__2_", "Skeleton_arm_joint_R__3_", nullptr, nullptr, "leg_joint_R_1", "leg_joint_R_2", "leg_joint_R_3", "leg_joint_R_5" }, {} }
	};

	//how a body is built, in meters and degrees
	struct Shape
	{
		double upperLeg = 0.45;
		double lowerLeg = 0.42;
		double ankle = 0.08;
		double arm = 0.28;
		double armAngle = 0.0; //below the horizontal
		double facing = 0.0; //around y, 0 is z
		bool isPlaced = false; //by a node that turns and scales, like in many files
		uint32_t axesSeed = 0; //0: all bones have the axes of the model
		glm::dvec3 root = glm::dvec3(0.0);
		double spineBend = 0.03;
		size_t skirtLength = 0; //bones that hang down from the hips
	};

	//a skeleton with the bones of a naming, the left side is x when it faces z
	class Humanoid
	{
	public:
		Humanoid(const Naming& naming, const Shape& shape)
		{
			const double hips = shape.ankle + shape.lowerLeg + shape.upperLeg + 0.05;
			add("root", "placement", "", shape.root);
			add(naming.hips, "hips", "placement", glm::dvec3(0.0, hips, 0.0));
			std::string parent = "hips";
			for (size_t i = 0; i < naming.spine.size(); ++i)
			{
				const double t = double(i) / double(naming.spine.size());
				const std::string part = "spine" + std::to_string(i);
				add(naming.spine[i], part, parent, glm::dvec3(0.0, hips + 0.1 + 0.4 * t, shape.spineBend * glm::sin(3.0 * t)));
				parent = part;
			}
			const std::string chest = parent;
			for (size_t i = 0; i < naming.neck.size(); ++i)
			{
				const std::string part = "neck" + std::to_string(i);
				add(naming.neck[i], part, parent, glm::dvec3(0.0, hips + 0.5 + 0.06 * double(i), 0.01 + 0.01 * double(i)));
				parent = part;
			}
			add(naming.head, "head", parent, glm::dvec3(0.0, hips + 0.65, 0.05));

			for (int side = 0; side < 2; ++side)
			{
				const Vector<const char*>& names = side == 0 ? naming.left : naming.right;
				const double x = side == 0 ? 1.0 : -1.0;
				const glm::dvec3 down(x * glm::cos(glm::radians(shape.armAngle)), -glm::sin(glm::radians(shape.armAngle)), 0.0);
				const glm::dvec3 shoulder(x * 0.18, hips + 0.45, 0.0);
				const glm::dvec3 hand = shoulder + down * (shape.arm * 1.9);
				const glm::dvec3 leg(x * 0.1, hips - 0.05, 0.0);
				const glm::dvec3 knee = leg - glm::dvec3(0.0, shape.upperLeg, 0.0);
				const glm::dvec3 foot = knee - glm::dvec3(0.0, shape.lowerLeg, 0.0);
				const std::pair<std::string, glm::dvec3> positions[] = { { chest, glm::dvec3(x * 0.04, hips + 0.45, 0.01) }, { "shoulder", shoulder }, { "upper arm", shoulder + down * shape.arm }, { "forearm", hand },
					{ "hand", hand + down * 0.03 + glm::dvec3(0.0, 0.0, 0.04) }, { "hand", hand + down * 0.09 },
					{ "hips", leg }, { "upper leg", knee }, { "lower leg", foot }, { "foot", foot + glm::dvec3(0.0, 0.03 - shape.ankle, 0.12) } };
				for (size_t i = 0; i < SIDE_PART_COUNT; ++i)
				{
					if (names[i] == nullptr) continue;
					std::string above = i == 0 || i == 6 ? positions[i].first : positions[i].first + SIDES[side];
					if (i == 1 && names[0] == nullptr) above = chest;
					add(names[i], SIDE_PARTS[i] + std::string(SIDES[side]), above, positions[i].second);
				}
			}
			for (const char* name : naming.others) add(name, std::string("other ") + name, "hips", glm::dvec3(0.1, hips, 0.2));
			for (size_t i = 0; i < shape.skirtLength; ++i)
			{
				const std::string number = std::to_string(i);
				add(("skirt_" + number).c_str(), "skirt" + number, i > 0 ? "skirt" + std::to_string(i - 1) : "hips", glm::dvec3(0.0, hips - 0.01 * double(i + 1), 0.1 + shape.arm));
			}
			create(shape);
		}

		//INVALID_BONE when the naming doesn't have it
		uint32_t find(const std::string& part) const
		{
			for (uint32_t i = 0; i < m_bones.size(); ++i)
			{
				if (m_bones[i].part == part) return i;
			}
			return INVALID_BONE;
		}
		size_t getBoneCount() const { return m_bones.size(); }
		const std::string& getPart(size_t bone) const { return m_bones[bone].part; }
		//how many bones a chain has, "spine" or "neck"
		size_t getLength(const char* chain) const
		{
			return size_t(std::count_if(m_bones.begin(), m_bones.end(), [&](const Bone& bone) { return bone.part.compare(0, strlen(chain), chain) == 0; }));
		}

		//every bone turns by up to an angle in degrees, and the hips move. The root only with movesRoot
		RCObjectPtr<AnimationClip> createClip(uint32_t seed, float duration, float maxAngle, bool movesRoot = false) const
		{
			Random random(seed);
			Vector<float> times;
			for (int i = 0; i <= 6; ++i) times.push_back(duration * float(i) / 6.f);
			ClipBuilder builder;
			for (uint32_t bone = movesRoot ? 0 : 1; bone < m_bones.size(); ++bone)
			{
				const BoneTransform& rest = skeleton->getRestTransform(bone);
				Vector<float> rotations, translations;
				for (size_t i = 0; i < times.size(); ++i)
				{
					const quatp turn = glm::angleAxis(glm::radians(random.range(0.f, maxAngle)), glm::normalize(random.vector(-1.f, 1.f) + vec3p(0.f, 0.f, 1e-3f)));
					append(rotations, turn * rest.rotation);
					append(translations, rest.translation + random.vector(-0.3f, 0.3f) * glm::length(rest.translation));
				}
				builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, rotations);
				if (bone <= 1) builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, times, translations);
			}
			return builder.create(skeleton, duration);
		}

		Skeleton* skeleton;
		Skin* skin;

	private:
		static constexpr const char* SIDES[] = { " left", " right" };
		static constexpr size_t SIDE_PART_COUNT = 10;
		static constexpr const char* SIDE_PARTS[] = { "shoulder", "upper arm", "forearm", "hand", "thumb", "middle finger", "upper leg", "lower leg", "foot", "toes" };

		struct Bone
		{
			std::string name;
			std::string part;
			uint32_t parent;
			glm::dvec3 position; //in model space
		};

		void add(const char* name, const std::string& part, const std::string& parent, const glm::dvec3& position)
		{
			m_bones.push_back({ name, part, find(parent), position });
		}

		void create(const Shape& shape)
		{
			Random random(shape.axesSeed);
			const glm::dquat none(1.0, 0.0, 0.0, 0.0);
			const glm::dquat facing = glm::angleAxis(glm::radians(shape.facing), glm::dvec3(0.0, 1.0, 0.0));
			const double scale = shape.isPlaced ? 0.01 : 1.0;
			Vector<glm::dquat> orientations;
			Vector<BoneDefinition> definitions;
			for (Bone& bone : m_bones)
			{
				const bool isRoot = bone.parent == INVALID_BONE;
				glm::dquat orientation = shape.axesSeed != 0 ? glm::dquat(random.rotation()) : none;
				if (isRoot) orientation = shape.isPlaced ? glm::angleAxis(glm::radians(-90.0), glm::dvec3(1.0, 0.0, 0.0)) : none;
				bone.position = facing * bone.position;
				BoneDefinition definition;
				definition.name = bone.name.c_str();
				definition.parent = bone.parent;
				definition.rest = makeTransform(vec3p(bone.position), quatp(orientation), vec3p(isRoot ? float(scale) : 1.f));
				if (!isRoot)
				{
					const glm::dquat toParent = glm::conjugate(orientations[bone.parent]);
					definition.rest.translation = vec3p(toParent * (bone.position - m_bones[bone.parent].position) / scale);
					definition.rest.rotation = quatp(toParent * orientation);
				}
				orientations.push_back(orientation);
				definitions.push_back(definition);
			}
			m_skeleton = own(createSkeleton("humanoid", definitions.data(), definitions.size()));
			skeleton = m_skeleton.get();
			m_skin = makeSkin(skeleton);
			skin = m_skin.get();
		}

		Vector<Bone> m_bones;
		RCObjectPtr<Skeleton> m_skeleton;
		RCObjectPtr<Skin> m_skin;
	};

	struct SkinnedVertex
	{
		uint16_t joints[4];
		uint16_t weights[4];
	};

	//shared, because Tracy keeps 4 MB for every thread that has ended
	JobSystem& getJobs(size_t threadCount)
	{
		static std::map<size_t, JobSystem> jobSystems;
		const auto [it, isNew] = jobSystems.try_emplace(threadCount);
		if (isNew) it->second.init(AnimationSystem::MAX_JOBS_PER_UPDATE, 0, threadCount);
		return it->second;
	}

	//a system with the job system that a scene would give it
	class World
	{
	public:
		explicit World(size_t threadCount = 4)
			:system(own(createAnimationSystem())), m_jobs(getJobs(threadCount))
		{
		}

		AnimationUpdateResult update(float seconds)
		{
			m_jobs.reset();
			return system->update(seconds, &m_jobs);
		}

		RCObjectPtr<Animator> createAnimator(Skeleton* skeleton, Skin* skin)
		{
			return own(system->createAnimator(skeleton, &skin, 1, skin));
		}

		//the pose at a time of the clock
		Vector<mat3x4p> evaluate(double time)
		{
			system->setPlaying(false);
			system->setTime(time);
			AnimationUpdateResult result = update(0.f);
			Vector<mat3x4p> matrices;
			for (size_t i = 0; i < result.poseCount; ++i)
			{
				matrices.append(result.poses[i].jointMatrices, result.poses[i].jointMatrices + result.poses[i].jointCount);
			}
			return matrices;
		}

		RCObjectPtr<AnimationSystem> system;

	private:
		JobSystem& m_jobs;
	};

	bool areIdentical(const Vector<mat3x4p>& a, const Vector<mat3x4p>& b)
	{
		return a.size() == b.size() && memcmp(a.data(), b.data(), a.size() * sizeof(mat3x4p)) == 0;
	}

	class AnimationTest
	{
	public:
		bool run()
		{
			struct Test
			{
				const char* name;
				void (AnimationTest::*function)();
			};
			const Test tests[] =
			{
				{ "step keys", &AnimationTest::testStepKeys },
				{ "linear keys", &AnimationTest::testLinearKeys },
				{ "cubic spline keys", &AnimationTest::testCubicSplineKeys },
				{ "times outside of the keys and short clips", &AnimationTest::testClamping },
				{ "hierarchy with scaled and rotated parents", &AnimationTest::testHierarchy },
				{ "bounds of a vertex between two joints", &AnimationTest::testBoundsOfOneVertex },
				{ "bounds contain the skinned vertices", &AnimationTest::testBounds },
				{ "loops, speeds and seeking", &AnimationTest::testPlayback },
				{ "same clock time, different steps", &AnimationTest::testClock },
				{ "stopped and held poses give no updates", &AnimationTest::testStopping },
				{ "time scale", &AnimationTest::testTimeScale },
				{ "fades", &AnimationTest::testFades },
				{ "interrupted fades don't jump", &AnimationTest::testInterruptedFades },
				{ "fades don't depend on the updates in between", &AnimationTest::testCallsBetweenUpdates },
				{ "root motion of loops", &AnimationTest::testRootMotionLoops },
				{ "root motion moves the character like the clip", &AnimationTest::testRootMotionPath },
				{ "root motion while fading", &AnimationTest::testRootMotionFades },
				{ "root motion modes and bones", &AnimationTest::testRootMotionSettings },
				{ "mixes", &AnimationTest::testMixes },
				{ "clips of a mix stay in step", &AnimationTest::testMixPhases },
				{ "bone masks", &AnimationTest::testBoneMasks },
				{ "layers", &AnimationTest::testLayers },
				{ "additive layers", &AnimationTest::testAdditiveLayers },
				{ "layers begin and end without a jump", &AnimationTest::testLayerFades },
				{ "changed mixes and layers don't jump", &AnimationTest::testLayerChanges },
				{ "root motion of mixes", &AnimationTest::testRootMotionMixes },
				{ "retargeting between equal skeletons with other names", &AnimationTest::testRetargetingToEqual },
				{ "names of bones are matched", &AnimationTest::testBoneMatching },
				{ "retargeting between different bodies", &AnimationTest::testRetargeting },
				{ "retargeting between opposite directions", &AnimationTest::testOppositeDirections },
				{ "retargeting from mirrored skeletons", &AnimationTest::testMirroredRestPose },
				{ "retargeting between spines of other lengths", &AnimationTest::testSpinesOfOtherLengths },
				{ "similar names of bones", &AnimationTest::testSimilarNames },
				{ "settings for retargeting", &AnimationTest::testRetargetSettings },
				{ "changed settings for retargeting", &AnimationTest::testRetargetSettingsWhilePlaying },
				{ "retargeted clips are like others", &AnimationTest::testBakedClips },
				{ "pose ids", &AnimationTest::testPoseIds },
				{ "groups share above their limit", &AnimationTest::testGroupLimits },
				{ "times and speeds in groups", &AnimationTest::testGroupTimes },
				{ "who can share", &AnimationTest::testGroupMembership },
				{ "nothing jumps in groups", &AnimationTest::testGroupChanges },
				{ "groups only depend on the clock", &AnimationTest::testGroupClock },
				{ "fades in groups", &AnimationTest::testGroupFades },
				{ "clips that end in groups", &AnimationTest::testGroupEnds },
				{ "groups with clips that have ended", &AnimationTest::testGroupEndedMembers },
				{ "root motion in groups", &AnimationTest::testGroupRootMotion },
				{ "groups without sharing", &AnimationTest::testSharingDisabled },
				{ "retargeting in groups", &AnimationTest::testGroupRetargeting },
				{ "update rates", &AnimationTest::testUpdateRates },
				{ "update rates by size", &AnimationTest::testScreenSizes },
				{ "held poses reach the clock", &AnimationTest::testHeldPosesReachClock },
				{ "limit of vertices", &AnimationTest::testVertexLimit },
				{ "update rates while figures join", &AnimationTest::testJoinsWithRates },
				{ "invalid definitions are refused", &AnimationTest::testInvalidDefinitions },
				{ "one and eight threads give the same bits", &AnimationTest::testThreads },
#ifdef NDEBUG
				{ "time per pose", &AnimationTest::measure },
#endif
			};

			bool passed = true;
			for (const Test& test : tests)
			{
				m_errorCount = 0;
				(this->*test.function)();
				printf("  %-6s %s\n", m_errorCount == 0 ? "ok" : "FAILED", test.name);
				passed = passed && m_errorCount == 0;
			}
			return passed;
		}

	private:
		void fail(const char* format, ...)
		{
			if (++m_errorCount > MAX_ERRORS_PRINTED) return;
			va_list args;
			va_start(args, format);
			printf("    ");
			vprintf(format, args);
			printf("\n");
			va_end(args);
		}

		void check(bool condition, const char* what)
		{
			if (!condition) fail("%s", what);
		}

		//plays a clip on a skeleton of one bone
		void checkSingleBone(const ClipBuilder& builder, float duration, double time, const BoneTransform& expected, double tolerance)
		{
			World world;
			RCObjectPtr<Skeleton> skeleton = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(7.f, 8.f, 9.f)) });
			RCObjectPtr<Skin> skin = makeSkin(skeleton);
			RCObjectPtr<Animator> animator = world.createAnimator(skeleton, skin);
			RCObjectPtr<AnimationClip> clip = builder.create(skeleton, duration);
			PlaySettings settings;
			settings.loop = false;
			animator->play(clip, settings);
			Vector<mat3x4p> matrices = world.evaluate(time);
			if (matrices.size() != 1)
			{
				fail("%zu matrices at %.4f s", matrices.size(), time);
				return;
			}
			double difference = getDifference(toMatrix(expected), matrices[0]);
			if (!(difference <= tolerance)) fail("difference %g at %.4f s", difference, time);
		}

		void testStepKeys()
		{
			ClipBuilder builder;
			builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::STEP, { 0.f, 0.5f, 0.7f }, { 1, 2, 3, 4, 5, 6, 7, 8, 9 });
			builder.add(0, ChannelPath::SCALE, ChannelInterpolation::STEP, { 0.1f }, { 2, 3, 4 });
			quatp none(1.f, 0.f, 0.f, 0.f);
			vec3p scale(2.f, 3.f, 4.f);
			checkSingleBone(builder, 1.f, 0.0, makeTransform(vec3p(1, 2, 3), none, scale), 1e-6);
			checkSingleBone(builder, 1.f, 0.48, makeTransform(vec3p(1, 2, 3), none, scale), 1e-6);
			checkSingleBone(builder, 1.f, 0.5, makeTransform(vec3p(4, 5, 6), none, scale), 1e-6);
			checkSingleBone(builder, 1.f, 42.0 / 60.0 + 1e-6, makeTransform(vec3p(7, 8, 9), none, scale), 1e-3);
			checkSingleBone(builder, 1.f, 1.0, makeTransform(vec3p(7, 8, 9), none, scale), 1e-6);
		}

		void testLinearKeys()
		{
			ClipBuilder builder;
			Vector<float> rotations;
			append(rotations, rotateZ(0.f));
			append(rotations, rotateZ(90.f));
			append(rotations, -rotateZ(180.f)); //the same rotation, but in the other hemisphere
			builder.add(0, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f, 1.f, 2.f }, rotations);
			builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 2.f }, { 0, 0, 0, 2, 4, 8 });
			for (double time : { 0.0, 0.25, 0.5, 0.7531, 1.0, 1.3, 1.999, 2.0 })
			{
				vec3p translation = vec3p(1, 2, 4) * float(time);
				checkSingleBone(builder, 2.f, time, makeTransform(translation, rotateZ(90.f * float(time))), 2e-6);
			}
		}

		void testCubicSplineKeys()
		{
			//x(t) = t^3 between 0 and 2, described by its values and slopes at the ends
			ClipBuilder cubic;
			cubic.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::CUBIC_SPLINE, { 0.f, 2.f }, { 9, 9, 9, 0, 0, 0, 0, 1, 0, 12, 1, 0, 8, 2, 0, 9, 9, 9 });
			for (double time : { 0.0, 0.5, 1.0, 1.75, 2.0 })
			{
				checkSingleBone(cubic, 2.f, time, makeTransform(vec3p(float(time * time * time), float(time), 0.f)), 1e-6);
			}

			//without tangents, halfway: the average of both keys, which is not a unit quaternion before it is normalized
			ClipBuilder rotation;
			Vector<float> values;
			quatp zero(0.f, 0.f, 0.f, 0.f);
			for (const quatp& value : { zero, rotateZ(0.f), zero, zero, rotateZ(120.f), zero }) append(values, value);
			rotation.add(0, ChannelPath::ROTATION, ChannelInterpolation::CUBIC_SPLINE, { 0.f, 1.f }, values);
			checkSingleBone(rotation, 1.f, 0.0, makeTransform(vec3p(7, 8, 9), rotateZ(0.f)), 1e-6);
			checkSingleBone(rotation, 1.f, 0.5, makeTransform(vec3p(7, 8, 9), rotateZ(60.f)), 1e-6);
			checkSingleBone(rotation, 1.f, 1.0, makeTransform(vec3p(7, 8, 9), rotateZ(120.f)), 1e-6);
		}

		void testClamping()
		{
			ClipBuilder builder;
			builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 1.f, 2.f }, { 1, 1, 1, 2, 2, 2 });
			checkSingleBone(builder, 3.f, 0.5, makeTransform(vec3p(1.f)), 1e-6);
			checkSingleBone(builder, 3.f, 1.5, makeTransform(vec3p(1.5f)), 1e-6);
			checkSingleBone(builder, 3.f, 2.5, makeTransform(vec3p(2.f)), 1e-6);
			checkSingleBone(builder, 3.f, 50.0, makeTransform(vec3p(2.f)), 1e-6);
			//cut off between two keys
			checkSingleBone(builder, 1.25f, 1.25, makeTransform(vec3p(1.25f)), 1e-6);
			//not a multiple of the sample interval, and shorter than one
			checkSingleBone(builder, 1.507f, 1.507, makeTransform(vec3p(1.507f)), 1e-6);
			ClipBuilder shortClip;
			shortClip.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 0.01f }, { 0, 0, 0, 1, 1, 1 });
			checkSingleBone(shortClip, 0.01f, 0.005, makeTransform(vec3p(0.5f)), 1e-6);
			//a single pose
			checkSingleBone(shortClip, 0.f, 3.0, makeTransform(vec3p(0.f)), 1e-6);
			checkSingleBone(ClipBuilder(), 1.f, 0.5, makeTransform(vec3p(7, 8, 9)), 1e-6);
		}

		void testHierarchy()
		{
			constexpr size_t BONE_COUNT = 40;
			constexpr size_t FRAME_COUNT = 31;
			Random random(1);
			for (int round = 0; round < 20; ++round)
			{
				Vector<uint32_t> parents;
				Vector<BoneTransform> rest;
				Vector<mat4p> inverseBind;
				for (size_t i = 0; i < BONE_COUNT; ++i)
				{
					parents.push_back(i == 0 || i == 7 ? INVALID_BONE : uint32_t(random.index(i)));
					rest.push_back(makeTransform(random.vector(-1.f, 1.f), random.rotation(), random.vector(0.7f, 1.4f)));
					mat4p matrix(1.f);
					for (int c = 0; c < 4; ++c) matrix[c] = vec4p(random.vector(-1.f, 1.f), c == 3 ? 1.f : 0.f);
					inverseBind.push_back(matrix);
				}
				RCObjectPtr<Skeleton> skeleton = makeSkeleton(parents, rest);
				RCObjectPtr<Skin> skin = makeSkin(skeleton, inverseBind.data());

				//30 keys per second, so that every key is also a sample. A third of the bones stay in their rest pose
				Vector<Vector<BoneTransform>> frames(FRAME_COUNT, rest);
				Vector<float> times;
				for (size_t i = 0; i < FRAME_COUNT; ++i) times.push_back(float(i / 30.0));
				ClipBuilder builder;
				for (uint32_t bone = 0; bone < BONE_COUNT; ++bone)
				{
					if (bone % 3 == 2) continue;
					Vector<float> rotations, translations, scales;
					for (Vector<BoneTransform>& frame : frames)
					{
						frame[bone].rotation = random.rotation();
						append(rotations, frame[bone].rotation);
						if (bone % 3 == 1) continue;
						frame[bone].translation = random.vector(-2.f, 2.f);
						frame[bone].scale = random.vector(0.5f, 1.5f);
						append(translations, frame[bone].translation);
						append(scales, frame[bone].scale);
					}
					builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, rotations);
					if (bone % 3 == 1) continue;
					builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, times, translations);
					builder.add(bone, ChannelPath::SCALE, ChannelInterpolation::LINEAR, times, scales);
				}

				World world;
				RCObjectPtr<Animator> animator = world.createAnimator(skeleton, skin);
				compareWithReference(world.evaluate(0.0), parents, rest, inverseBind);

				PlaySettings settings;
				settings.loop = false;
				animator->play(builder.create(skeleton, 1.f), settings);
				for (size_t frame : { 0, 1, 13, 29, 30 })
				{
					compareWithReference(world.evaluate(frame / 30.0), parents, frames[frame], inverseBind);
				}
			}
		}

		void compareWithReference(const Vector<mat3x4p>& matrices, const Vector<uint32_t>& parents, const Vector<BoneTransform>& pose, const Vector<mat4p>& inverseBind)
		{
			if (matrices.size() != pose.size())
			{
				fail("%zu matrices for %zu joints", matrices.size(), pose.size());
				return;
			}
			Vector<Matrix> bones;
			for (size_t i = 0; i < pose.size(); ++i)
			{
				Matrix local = toMatrix(pose[i]);
				bones.push_back(parents[i] == INVALID_BONE ? local : multiply(bones[parents[i]], local));
				double difference = getDifference(multiply(bones[i], toMatrix(inverseBind[i])), matrices[i]);
				if (!(difference < 2e-5)) fail("joint %zu differs by %g", i, difference);
			}
		}

		//the bounds reach from where one joint moves it to where the other one does, however small a weight is
		void testBoundsOfOneVertex()
		{
			World world;
			RCObjectPtr<Skeleton> skeleton = makeSkeleton({ INVALID_BONE, INVALID_BONE }, { makeTransform(vec3p(0.f)), makeTransform(vec3p(10.f, 0.f, -5.f)) });
			RCObjectPtr<Skin> skin = makeSkin(skeleton);
			vec3p position(1.f, 2.f, 3.f);
			SkinnedVertex vertex = { { 0, 1, 0, 0 }, { 65534, 1, 0, 0 } };
			skin->addGeometry(&position, vertex.joints, 4, 1);
			RCObjectPtr<Animator> animator = world.createAnimator(skeleton, skin);
			AABB bounds = world.update(0.f).poses[0].bounds;
			check(glm::length(bounds.min - vec3(1.f, 2.f, -2.f)) < 1e-5f && glm::length(bounds.max - vec3(11.f, 2.f, 3.f)) < 1e-5f, "wrong bounds");
		}

		void testBounds()
		{
			constexpr size_t JOINT_COUNT = 24;
			constexpr size_t POSE_COUNT = 1000;
			Random random(2);

			for (size_t influences : { 4, 8 })
			{
				Vector<uint32_t> parents;
				Vector<BoneTransform> rest;
				for (size_t i = 0; i < JOINT_COUNT; ++i)
				{
					parents.push_back(i == 0 ? INVALID_BONE : uint32_t(random.index(i)));
					rest.push_back(makeTransform(vec3p(0.f)));
				}
				RCObjectPtr<Skeleton> skeleton = makeSkeleton(parents, rest);
				RCObjectPtr<Skin> skin = makeSkin(skeleton);

				//two meshes. The last joint moves nothing, and unused influences have joints that don't exist.
				Vector<vec3p> positions;
				Vector<SkinnedVertex> vertices;
				AABB meshBounds = AABB::createEmpty();
				for (int mesh = 0; mesh < 2; ++mesh)
				{
					size_t firstVertex = positions.size();
					size_t firstBlock = vertices.size();
					for (int i = 0; i < 150; ++i)
					{
						positions.push_back(random.vector(-1.f, 1.f) + vec3p(float(mesh) * 3.f, 0.f, 0.f));
						meshBounds.encapsulate(vec3(positions.back()));
						uint32_t remaining = 65535;
						for (size_t block = 0; block < influences / 4; ++block)
						{
							SkinnedVertex vertex;
							for (size_t k = 0; k < 4; ++k)
							{
								bool isLast = block * 4 + k + 1 == influences;
								uint32_t weight = isLast ? remaining : uint32_t(random.index(remaining + 1));
								if (i % 5 == 0) weight = block + k == 0 ? 65535 : 0;
								remaining -= weight;
								vertex.weights[k] = uint16_t(weight);
								vertex.joints[k] = weight > 0 ? uint16_t(random.index(JOINT_COUNT - 1)) : uint16_t(0xFFFF);
							}
							vertices.push_back(vertex);
						}
					}
					skin->addGeometry(positions.data() + firstVertex, vertices[firstBlock].joints, influences, positions.size() - firstVertex);
				}

				World world;
				Vector<RCObjectPtr<Animator>> animators;
				animators.push_back(world.createAnimator(skeleton, skin));
				const PoseUpdate restPose = world.update(0.f).poses[0];
				check(glm::all(glm::lessThan(glm::abs(restPose.bounds.min - meshBounds.min), vec3(1e-5f))) &&
					glm::all(glm::lessThan(glm::abs(restPose.bounds.max - meshBounds.max), vec3(1e-5f))), "the bounds of the rest pose are not those of the vertices");
				animators.clear();

				for (size_t pose = 0; pose < POSE_COUNT; ++pose)
				{
					ClipBuilder builder;
					for (uint32_t bone = 0; bone < JOINT_COUNT; ++bone)
					{
						Vector<float> rotation, translation, scale;
						append(rotation, random.rotation());
						append(translation, random.vector(-1.f, 1.f));
						vec3p size = random.vector(0.6f, 1.3f);
						append(scale, random.index(4) == 0 ? vec3p(-size.x, size.y, size.z) : size);
						builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f }, rotation);
						builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f }, translation);
						builder.add(bone, ChannelPath::SCALE, ChannelInterpolation::LINEAR, { 0.f }, scale);
					}
					animators.push_back(world.createAnimator(skeleton, skin));
					animators.back()->play(builder.create(skeleton, 0.f), PlaySettings());
				}

				AnimationUpdateResult result = world.update(0.f);
				if (result.poseCount != POSE_COUNT) fail("%zu poses instead of %zu", result.poseCount, POSE_COUNT);
				for (size_t i = 0; i < result.poseCount; ++i)
				{
					checkVerticesInside(result.poses[i], positions, vertices, influences / 4);
				}
			}
		}

		void checkVerticesInside(const PoseUpdate& pose, const Vector<vec3p>& positions, const Vector<SkinnedVertex>& vertices, size_t blocksPerVertex)
		{
			double tolerance = 1e-5 * (1.0 + glm::max(glm::length(pose.bounds.min), glm::length(pose.bounds.max)));
			for (size_t i = 0; i < positions.size(); ++i)
			{
				double skinned[3] = {};
				for (size_t k = 0; k < blocksPerVertex * 4; ++k)
				{
					const SkinnedVertex& vertex = vertices[i * blocksPerVertex + k / 4];
					if (vertex.weights[k % 4] == 0) continue;
					const mat3x4p& matrix = pose.jointMatrices[vertex.joints[k % 4]];
					for (int r = 0; r < 3; ++r)
					{
						const vec4p& row = matrix.rows[r];
						skinned[r] += vertex.weights[k % 4] / 65535.0 * (double(row.x) * positions[i].x + double(row.y) * positions[i].y + double(row.z) * positions[i].z + row.w);
					}
				}
				for (int r = 0; r < 3; ++r)
				{
					if (!(skinned[r] >= pose.bounds.min[r] - tolerance && skinned[r] <= pose.bounds.max[r] + tolerance))
					{
						fail("pose %u: vertex %zu is outside of the bounds", pose.pose, i);
						return;
					}
				}
			}
		}

		//moves by one unit per second along x for two seconds
		struct Mover
		{
			Mover()
				:skeleton(makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) })),
				skin(makeSkin(skeleton))
			{
				ClipBuilder builder;
				builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 2.f }, { 0, 0, 0, 2, 0, 0 });
				clip = builder.create(skeleton, 2.f);
				animator = world.createAnimator(skeleton, skin);
			}

			void play(bool loop, float speed, float startTime = 0.f)
			{
				PlaySettings settings;
				settings.loop = loop;
				settings.speed = speed;
				settings.startTime = startTime;
				animator->play(clip, settings);
			}

			World world;
			RCObjectPtr<Skeleton> skeleton;
			RCObjectPtr<Skin> skin;
			RCObjectPtr<AnimationClip> clip;
			RCObjectPtr<Animator> animator;
		};

		void expectPosition(Mover& mover, float seconds, float expected, const char* what)
		{
			AnimationUpdateResult result = mover.world.update(seconds);
			if (result.poseCount != 1)
			{
				fail("%s: %zu poses", what, result.poseCount);
				return;
			}
			float x = result.poses[0].jointMatrices[0].rows[0].w;
			if (!(glm::abs(x - expected) < 1e-5f) || !(glm::abs(mover.animator->getTime() - expected) < 1e-5f))
			{
				fail("%s: at %f with time %f instead of %f", what, x, mover.animator->getTime(), expected);
			}
		}

		void testPlayback()
		{
			Mover mover;
			mover.play(true, 1.f, 1.5f);
			expectPosition(mover, 0.f, 1.5f, "start time");
			expectPosition(mover, 0.25f, 1.75f, "playing");
			expectPosition(mover, 10.f, 0.f, "long frame, limited to 0.25 seconds");
			mover.world.system->step(4.5);
			expectPosition(mover, 0.f, 0.5f, "several loops");
			//just before the end it still moves towards the last sample and not back to the first
			mover.animator->setTime(1.995f);
			expectPosition(mover, 0.f, 1.995f, "end of the loop");
			mover.animator->setSpeed(2.f);
			expectPosition(mover, 0.125f, 0.245f, "speed 2");
			mover.animator->setSpeed(-1.f);
			expectPosition(mover, 0.125f, 0.12f, "backwards");
			expectPosition(mover, 0.25f, 1.87f, "backwards over the start");

			mover.play(false, 1.f, 1.9f);
			expectPosition(mover, 0.25f, 2.f, "held at the end");
			mover.animator->setSpeed(-1.f);
			expectPosition(mover, 0.25f, 1.75f, "backwards from the end");
			mover.world.system->step(100.0);
			expectPosition(mover, 0.f, 0.f, "held at the start");
			mover.world.system->setTime(0.0);
			mover.play(true, 1.f);
			expectPosition(mover, 0.25f, 0.25f, "clock set back");

			mover.animator->play(nullptr, PlaySettings());
			expectPosition(mover, 0.f, 0.f, "rest pose");
		}

		void testClock()
		{
			//parts of a second that are exact in binary, so that both ways lead to the same time
			Crowd reference(1, 5, 20);
			Vector<mat3x4p> expected = reference.evaluate(3.75);
			for (double step : { 0.25, 0.125, 0.0078125 })
			{
				Crowd crowd(1, 5, 20);
				Vector<mat3x4p> matrices;
				for (double time = 0.0; time < 3.75; time += step)
				{
					matrices = crowd.update(float(step));
				}
				if (crowd.world.system->getTime() != 3.75) fail("the clock is at %f", crowd.world.system->getTime());
				if (!areIdentical(matrices, expected)) fail("steps of %f s give other matrices", step);
			}

			reference.evaluate(1.0);
			check(areIdentical(reference.evaluate(3.75), expected), "going back to a time gives other matrices");
		}

		void expectPoses(Mover& mover, float seconds, size_t expected, const char* what)
		{
			AnimationUpdateResult result = mover.world.update(seconds);
			if (result.poseCount != expected) fail("%s: %zu poses instead of %zu", what, result.poseCount, expected);
		}

		void testStopping()
		{
			Mover mover;
			AnimationSystem* system = mover.world.system.get();
			expectPoses(mover, 0.01f, 1, "new animator");
			expectPoses(mover, 0.01f, 0, "nothing played");
			mover.play(true, 1.f);
			expectPoses(mover, 0.01f, 1, "playing");
			expectPoses(mover, 0.01f, 1, "playing");

			double time = system->getTime();
			system->setPlaying(false);
			for (int i = 0; i < 3; ++i) expectPoses(mover, 0.01f, 0, "stopped");
			check(system->getTime() == time, "the clock moved while stopped");
			system->step(0.5);
			expectPoses(mover, 0.01f, 1, "step while stopped");
			expectPoses(mover, 0.01f, 0, "after the step");
			system->setTime(0.1);
			expectPoses(mover, 0.01f, 1, "time set while stopped");
			expectPoses(mover, 0.01f, 0, "after the time was set");
			mover.animator->setTime(0.7f);
			expectPoses(mover, 0.01f, 1, "seek while stopped");
			mover.play(true, 1.f, 0.7f);
			expectPoses(mover, 0.01f, 1, "played while stopped");
			expectPoses(mover, 0.01f, 0, "after that");
			{
				RCObjectPtr<Animator> second = mover.world.createAnimator(mover.skeleton, mover.skin);
				expectPoses(mover, 0.01f, 1, "animator created while stopped");
			}
			expectPoses(mover, 0.01f, 0, "and released again");

			system->setPlaying(true);
			expectPoses(mover, 0.01f, 1, "playing again");
			mover.animator->setSpeed(0.f);
			expectPoses(mover, 0.01f, 0, "speed 0");
			mover.play(false, 1.f, 1.9f);
			expectPoses(mover, 0.2f, 1, "reaching the end");
			expectPoses(mover, 0.01f, 0, "held at the end");
		}

		void testTimeScale()
		{
			Mover mover;
			mover.play(true, 1.f);
			mover.world.system->setTimeScale(0.5);
			expectPosition(mover, 0.25f, 0.125f, "half speed");
			expectPosition(mover, 10.f, 0.25f, "a long frame is limited before it is scaled");
			mover.world.system->step(0.5);
			expectPosition(mover, 0.f, 0.75f, "steps are not scaled");
			mover.world.system->setTimeScale(0.0);
			expectPoses(mover, 0.1f, 0, "scale 0");
		}

		//two clips of one bone, and what they do in double precision
		struct Fader
		{
			Fader()
				:skeleton(makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(7.f, 8.f, 9.f)) })),
				skin(makeSkin(skeleton))
			{
				Vector<float> rotations;
				append(rotations, getFirst(0.0).rotation);
				append(rotations, getFirst(4.0).rotation);
				ClipBuilder builder;
				builder.add(0, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f, 4.f }, rotations);
				builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 4.f }, { 0, 0, 0, 4, 0, 0 });
				first = builder.create(skeleton, 4.f);

				rotations.clear();
				append(rotations, getSecond(0.0).rotation);
				append(rotations, getSecond(4.0).rotation);
				ClipBuilder secondBuilder;
				secondBuilder.add(0, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f, 4.f }, rotations);
				secondBuilder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 4.f }, { 0, 0, 1, 0, 8, 1 });
				secondBuilder.add(0, ChannelPath::SCALE, ChannelInterpolation::LINEAR, { 0.f }, { 2, 2, 2 });
				second = secondBuilder.create(skeleton, 4.f);
			}

			static BoneTransform getFirst(double time) { return makeTransform(vec3p(float(time), 0.f, 0.f), rotateZ(float(30.0 + 20.0 * time))); }
			//in the other hemisphere
			static BoneTransform getSecond(double time) { return makeTransform(vec3p(0.f, float(2.0 * time), 1.f), -rotateZ(float(-40.0 + 20.0 * time)), vec3p(2.f)); }

			static Matrix blend(const BoneTransform& a, const BoneTransform& b, double weight)
			{
				double sign = glm::dot(glm::dquat(a.rotation), glm::dquat(b.rotation)) < 0.0 ? -1.0 : 1.0;
				BoneTransform result;
				result.rotation = quatp(glm::normalize(glm::dquat(a.rotation) * (1.0 - weight) + glm::dquat(b.rotation) * (sign * weight)));
				result.translation = vec3p(glm::dvec3(a.translation) * (1.0 - weight) + glm::dvec3(b.translation) * weight);
				result.scale = vec3p(glm::dvec3(a.scale) * (1.0 - weight) + glm::dvec3(b.scale) * weight);
				return toMatrix(result);
			}

			//the pose of a clip that plays alone
			Vector<mat3x4p> evaluateAlone(AnimationClip* clip, float time)
			{
				World world;
				RCObjectPtr<Animator> animator = world.createAnimator(skeleton, skin);
				animator->play(clip, makeSettings(false, 1.f, time));
				return world.evaluate(0.0);
			}

			RCObjectPtr<Skeleton> skeleton;
			RCObjectPtr<Skin> skin;
			RCObjectPtr<AnimationClip> first;
			RCObjectPtr<AnimationClip> second;
		};

		void expectMatrix(const Vector<mat3x4p>& matrices, const Matrix& expected, const char* what)
		{
			double difference = matrices.size() == 1 ? getDifference(expected, matrices[0]) : 1e30;
			if (!(difference < 2e-6)) fail("%s: %zu matrices, difference %g", what, matrices.size(), difference);
		}

		void testFades()
		{
			Fader fader;
			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(fader.skeleton, fader.skin);
			animator->play(fader.first, makeSettings(false, 1.f, 0.f, 0.5f));
			check(areIdentical(world.evaluate(0.0), fader.evaluateAlone(fader.first, 0.f)), "the first clip of an animator fades");
			world.evaluate(1.0);

			//both clips go on during the fade
			animator->play(fader.second, makeSettings(false, 1.f, 0.25f, 0.5f));
			check(animator->getClip() == fader.second.get() && animator->getTime() == 0.25f, "the new clip is not the current one");
			check(areIdentical(world.evaluate(1.0), fader.evaluateAlone(fader.first, 1.f)), "a fade doesn't begin at the old clip");
			Vector<mat3x4p> middle;
			for (double time : { 0.0625, 0.25, 0.4375 })
			{
				middle = world.evaluate(1.0 + time);
				expectMatrix(middle, Fader::blend(Fader::getFirst(1.0 + time), Fader::getSecond(0.25 + time), time / 0.5), "during the fade");
			}
			check(areIdentical(world.evaluate(1.5), fader.evaluateAlone(fader.second, 0.75f)), "a fade doesn't end at the new clip");
			check(areIdentical(world.evaluate(1.75), fader.evaluateAlone(fader.second, 1.f)), "the old clip is still visible after the fade");
			check(areIdentical(world.evaluate(1.4375), middle), "going back into a fade gives other matrices");
			check(world.evaluate(1.4375).empty(), "a fade is evaluated again while the clock stands");
			world.evaluate(2.0);

			//to the rest pose and back, and without a fade while one is going on
			const BoneTransform rest = fader.skeleton->getRestTransform(0);
			animator->play(nullptr, makeSettings(true, 1.f, 0.f, 1.f));
			expectMatrix(world.evaluate(2.25), Fader::blend(Fader::getSecond(1.5), rest, 0.25), "fading to the rest pose");
			expectMatrix(world.evaluate(3.0), toMatrix(rest), "rest pose");
			animator->play(fader.first, makeSettings(false, 1.f, 0.f, 1.f));
			expectMatrix(world.evaluate(3.5), Fader::blend(rest, Fader::getFirst(0.5), 0.5), "fading from the rest pose");
			animator->play(fader.second, makeSettings(false, 1.f, 2.f));
			check(areIdentical(world.evaluate(3.5), fader.evaluateAlone(fader.second, 2.f)), "a clip without a fade doesn't start at once");

			//a clip that has ended is held while it fades out
			world.evaluate(8.0);
			animator->play(fader.first, makeSettings(false, 0.f, 1.f, 0.5f));
			expectMatrix(world.evaluate(8.25), Fader::blend(Fader::getSecond(4.0), Fader::getFirst(1.0), 0.5), "fading from the end of a clip");
		}

		void testInterruptedFades()
		{
			//the snapshot is the blended pose, not one of the clips
			Fader fader;
			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(fader.skeleton, fader.skin);
			animator->play(fader.first, makeSettings(false));
			world.evaluate(1.0);
			animator->play(fader.second, makeSettings(false, 1.f, 0.f, 1.f));
			Vector<mat3x4p> before = world.evaluate(1.5);
			animator->play(fader.first, makeSettings(false, 0.f, 3.f, 1.f));
			check(areIdentical(world.evaluate(1.5), before), "the pose jumps when a fade is interrupted");
			Vector<mat3x4p> middle = world.evaluate(2.0);
			for (int r = 0; r < 3 && middle.size() == 1; ++r)
			{
				double expected = 0.5 * before[0].rows[r].w + 0.5 * (r == 0 ? 3.0 : 0.0);
				if (!(std::abs(middle[0].rows[r].w - expected) < 1e-6)) fail("half way from a snapshot at %f instead of %f", middle[0].rows[r].w, expected);
			}
			check(areIdentical(world.evaluate(2.5), fader.evaluateAlone(fader.first, 3.f)), "a fade from a snapshot doesn't end at the new clip");

			//many characters that change their clips at random times
			Crowd crowd(4, 6, 40);
			Random random(7);
			double time = 0.0;
			Vector<mat3x4p> last = crowd.evaluate(time);
			for (int i = 0; i < 300; ++i)
			{
				for (size_t k = 0; k < 10; ++k) crowd.playRandomClip(random);
				if (!areIdentical(crowd.evaluate(time), last)) fail("round %d: the pose jumps when clips are changed", i);
				double difference = getDifference(last, crowd.evaluate(time + 1e-5));
				if (!(difference < 0.01)) fail("round %d: the pose jumps by %g after clips were changed", i, difference);
				time += random.range(0.f, 0.2f);
				last = crowd.evaluate(time);
			}
		}

		//the same calls at the same clock times, with and without updates in between
		void testCallsBetweenUpdates()
		{
			constexpr int STEP_COUNT = 64;
			Crowd often(4, 8, 40);
			Crowd rarely(4, 8, 40);
			Random oftenRandom(9);
			Random rarelyRandom(9);
			for (Crowd* crowd : { &often, &rarely })
			{
				crowd->world.system->setPlaying(false);
				for (size_t i = 0; i < 40; i += 2) crowd->setRootMotion(i, true);
			}
			for (int step = 1; step <= STEP_COUNT; ++step)
			{
				for (int part = 0; part < 4; ++part)
				{
					often.world.system->step(0.015625);
					often.update(0.f);
				}
				rarely.world.system->step(0.0625);
				for (size_t k = 0; k < 12; ++k)
				{
					often.playRandomClip(oftenRandom);
					rarely.playRandomClip(rarelyRandom);
					often.changeRandomLayer(oftenRandom);
					rarely.changeRandomLayer(rarelyRandom);
				}
				if (step % 8 != 0) continue;
				if (!areIdentical(often.update(0.f), rarely.update(0.f))) fail("step %d: the matrices differ", step);
			}

			//only the last of several calls in one frame counts
			Fader fader;
			World world;
			RCObjectPtr<Animator> animators[2];
			for (RCObjectPtr<Animator>& animator : animators)
			{
				animator = world.createAnimator(fader.skeleton, fader.skin);
				animator->play(fader.first, makeSettings(false));
			}
			world.evaluate(1.0);
			animators[0]->play(fader.second, makeSettings(false, 1.f, 1.f, 0.3f));
			animators[0]->play(nullptr, makeSettings(false, 1.f, 1.f, 0.1f));
			for (RCObjectPtr<Animator>& animator : animators) animator->play(fader.second, makeSettings(false, 1.f, 0.f, 1.f));
			Vector<mat3x4p> matrices = world.evaluate(1.25);
			check(matrices.size() == 2 && memcmp(&matrices[0], &matrices[1], sizeof(mat3x4p)) == 0, "a clip that was never visible changes the fade");
		}

		//Hips and a leg below an armature that is in centimeters with z up, as many files have it. The hips run along a curve
		struct Walker
		{
			static constexpr double DURATION = 1.3;

			//speeds per second, in meters and radians
			Walker(double speed, double turnSpeed, const vec3p& armatureScale = vec3p(0.01f))
				:m_speed(speed),
				m_turnSpeed(turnSpeed),
				m_armature(makeTransform(vec3p(0.3f, 0.f, 0.f), glm::angleAxis(glm::radians(-90.f), vec3p(1.f, 0.f, 0.f)), armatureScale))
			{
				skeleton = makeSkeleton({ INVALID_BONE, 0, 1 }, { m_armature, makeTransform(vec3p(0.f, 0.f, 95.f)), makeTransform(vec3p(9.f, 0.f, -2.f)) });
				skin = makeSkin(skeleton);
				clip = createClip(skeleton);
			}

			//where the hips are in model space
			glm::dvec3 getPosition(double time) const
			{
				double angle = m_turnSpeed * time;
				double length = m_turnSpeed != 0.0 ? 2.0 * std::sin(0.5 * angle) / m_turnSpeed : time;
				return glm::dvec3(0.35 + m_speed * length * std::sin(0.5 * angle), 0.95 + 0.03 * std::sin(20.0 * time), 0.1 + m_speed * length * std::cos(0.5 * angle));
			}

			//duration: the same movement in another time
			RCObjectPtr<AnimationClip> createClip(Skeleton* target, double duration = DURATION) const
			{
				const float end = float(duration);
				glm::dmat4 armature = glm::translate(glm::dmat4(1.0), glm::dvec3(m_armature.translation)) * glm::mat4_cast(glm::dquat(m_armature.rotation)) *
					glm::scale(glm::dmat4(1.0), glm::dvec3(m_armature.scale));
				bool isMirrored = glm::determinant(armature) < 0.0;
				Vector<float> times, translations, rotations, legRotations;
				for (int i = 0; i <= 78; ++i)
				{
					double time = DURATION * i / 78.0;
					times.push_back(float(duration * i / 78.0));
					append(translations, vec3p(glm::inverse(armature) * glm::dvec4(getPosition(time), 1.0)));
					//the up axis of the armature is z. Swaying and nodding don't turn the character
					double nod = 0.2 * std::sin(30.0 * time);
					append(rotations, quatp(glm::angleAxis(m_turnSpeed * time * (isMirrored ? -1.0 : 1.0), glm::dvec3(0.0, 0.0, 1.0)) * glm::angleAxis(nod, glm::dvec3(1.0, 0.0, 0.0))));
					append(legRotations, quatp(glm::angleAxis(3.0 * nod, glm::dvec3(1.0, 0.0, 0.0))));
				}
				ClipBuilder builder;
				//files often have keys for bones that don't move, with some noise
				builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, end }, { 0.3f, 0.f, 0.f, 0.3000001f, 0.f, 0.f });
				builder.add(2, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, end }, { 9.f, 0.f, -2.f, 9.f, 0.f, -2.f });
				builder.add(1, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, times, translations);
				builder.add(1, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, rotations);
				builder.add(2, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, legRotations);
				return builder.create(target, end);
			}

			//how a whole loop moves the character. Without turning it only slides
			Matrix getLoop(bool withTurning) const
			{
				glm::dvec3 start = getPosition(0.0);
				glm::dvec3 end = getPosition(DURATION);
				double angle = withTurning ? m_turnSpeed * DURATION : 0.0;
				double c = std::cos(angle);
				double s = std::sin(angle);
				return { { { c, 0.0, s, end.x - c * start.x - s * start.z }, { 0.0, 1.0, 0.0, 0.0 }, { -s, 0.0, c, end.z + s * start.x - c * start.z } } };
			}

			RCObjectPtr<Skeleton> skeleton;
			RCObjectPtr<Skin> skin;
			RCObjectPtr<AnimationClip> clip;

		private:
			double m_speed;
			double m_turnSpeed;
			BoneTransform m_armature;
		};

		//an animator and the character it moves
		struct Actor
		{
			Actor(Walker& walker, RootMotionMode mode, bool withTurning = false)
				:animator(world.createAnimator(walker.skeleton, walker.skin)),
				place(IDENTITY),
				motionCount(0)
			{
				RootMotionSettings settings;
				settings.mode = mode;
				settings.withTurning = withTurning;
				animator->setRootMotion(settings);
				world.system->setPlaying(false);
			}

			//time of the clock. Returns the matrices in the world
			Vector<Matrix> evaluate(double time)
			{
				world.system->setTime(time);
				AnimationUpdateResult result = world.update(0.f);
				for (size_t i = 0; i < result.rootMotionCount; ++i)
				{
					place = multiply(place, toMatrix(result.rootMotions[i]));
					++motionCount;
				}
				Vector<Matrix> matrices;
				for (size_t i = 0; i < 3 && result.poseCount > 0; ++i)
				{
					pose[i] = result.poses[0].jointMatrices[i];
				}
				for (const mat3x4p& matrix : pose) matrices.push_back(multiply(place, toMatrix(matrix)));
				return matrices;
			}

			World world;
			RCObjectPtr<Animator> animator;
			Matrix place;
			size_t motionCount;
			mat3x4p pose[3];
		};

		void expectPlace(const Actor& actor, const Matrix& expected, double tolerance, const char* what)
		{
			double difference = getDifference(expected, actor.place);
			if (!(difference < tolerance)) fail("%s: difference %g", what, difference);
		}

		void testRootMotionLoops()
		{
			for (double turnSpeed : { 0.0, 0.9, -2.5 })
			{
				Walker walker(1.4, turnSpeed);
				for (bool withTurning : { false, true })
				{
					const Matrix loop = walker.getLoop(withTurning);
					Matrix tenLoops = IDENTITY;
					for (int i = 0; i < 10; ++i) tenLoops = multiply(tenLoops, loop);

					for (double step : { 0.0171, 0.25, 13.0 })
					{
						Actor actor(walker, RootMotionMode::EXTRACT, withTurning);
						actor.animator->play(walker.clip, makeSettings(true));
						for (double time = 0.0; time < 13.0; time += step) actor.evaluate(time);
						actor.evaluate(13.0);
						expectPlace(actor, tenLoops, 2e-5, "ten loops");
						actor.evaluate(14.0);
						for (double time = 13.0; time > 0.0; time -= step) actor.evaluate(time);
						actor.evaluate(0.0);
						expectPlace(actor, IDENTITY, 2e-5, "back to the start");

						//the same way with a negative speed
						actor.animator->setSpeed(-1.f);
						for (double time = 0.0; time < 13.0; time += step) actor.evaluate(time);
						actor.evaluate(13.0);
						actor.animator->setSpeed(1.f);
						actor.evaluate(26.0);
						expectPlace(actor, IDENTITY, 4e-5, "backwards and forwards");
					}

					//seeking doesn't move the character
					Actor actor(walker, RootMotionMode::EXTRACT, withTurning);
					actor.animator->play(walker.clip, makeSettings(true));
					actor.animator->setTime(0.8f);
					actor.evaluate(0.0);
					check(actor.motionCount == 0, "seeking moves the character");
				}
			}
		}

		//the character and its pose together do what the clip does without root motion
		void testRootMotionPath()
		{
			for (const vec3p& scale : { vec3p(0.01f), vec3p(-0.01f, 0.01f, 0.01f) })
			{
				for (double turnSpeed : { 0.0, 1.7 })
				{
					Walker walker(1.4, turnSpeed, scale);
					for (bool withTurning : { false, true })
					{
						Actor kept(walker, RootMotionMode::KEEP);
						Actor extracted(walker, RootMotionMode::EXTRACT, withTurning);
						for (Actor* actor : { &kept, &extracted }) actor->animator->play(walker.clip, makeSettings(false));
						const Matrix start = toMatrix(extracted.evaluate(0.0).size() == 3 ? extracted.pose[1] : mat3x4p());
						for (double time : { 0.0, 0.3, 0.31, 1.0, 0.777, 1.29, 1.3, 5.0 })
						{
							Vector<Matrix> expected = kept.evaluate(time);
							Vector<Matrix> matrices = extracted.evaluate(time);
							//the armature doesn't move, so only the bones below it count
							for (size_t i = 1; i < 3; ++i)
							{
								double difference = getDifference(expected[i], matrices[i]);
								if (!(difference < 2e-5)) fail("bone %zu differs by %g at %.3f s", i, difference, time);
							}
							for (int r = 0; r < 3; r += 2)
							{
								if (!(std::abs(extracted.pose[1].rows[r].w - start.m[r][3]) < 1e-5)) fail("the hips move in the pose at %.3f s", time);
							}
						}
						check(kept.motionCount == 0, "a character moves without root motion");
						size_t motionCount = extracted.motionCount;
						extracted.evaluate(6.0);
						check(extracted.motionCount == motionCount, "a clip that has ended moves the character");
					}
				}
			}
		}

		void testRootMotionFades()
		{
			//constant speeds along z, so the way is known: the weights are linear
			Walker walker(1.0, 0.0);
			Walker runner(4.0, 0.0);
			RCObjectPtr<AnimationClip> run = runner.createClip(walker.skeleton);
			for (double step : { 0.0171, 0.011, 0.1, 10.0 })
			{
				auto advance = [step](Actor& actor, double from, double to)
				{
					for (double time = from; time < to; time += step) actor.evaluate(time);
					actor.evaluate(to);
				};
				auto expectWay = [this](Actor& actor, double expected, const char* what)
				{
					expectPlace(actor, { { { 1.0, 0.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0, 0.0 }, { 0.0, 0.0, 1.0, expected } } }, 2e-4, what);
				};

				Actor actor(walker, RootMotionMode::EXTRACT);
				actor.animator->play(walker.clip, makeSettings(true));
				advance(actor, 0.0, 1.0);
				actor.animator->play(run, makeSettings(true, 1.f, 0.f, 0.5f));
				advance(actor, 1.0, 1.25);
				expectWay(actor, 1.0 + 0.25 * (1.0 + 2.5) * 0.5, "half a fade");
				advance(actor, 1.25, 2.0);
				expectWay(actor, 1.0 + 0.5 * 2.5 + 0.5 * 4.0, "after a fade");
				//back into the fade and forward again
				actor.evaluate(1.25);
				expectWay(actor, 1.0 + 0.25 * (1.0 + 2.5) * 0.5, "back into a fade");
				actor.evaluate(0.0);
				expectWay(actor, 0.0, "back over a fade");
				advance(actor, 0.0, 2.0);

				//interrupted half way, at 2.5 m/s, and then to a stop
				actor.animator->play(walker.clip, makeSettings(true, 1.f, 0.f, 0.5f));
				advance(actor, 2.0, 2.25);
				double way = 4.25 + 0.25 * (4.0 + 2.5) * 0.5;
				expectWay(actor, way, "half of the second fade");
				actor.animator->play(nullptr, makeSettings(true, 1.f, 0.f, 0.5f));
				advance(actor, 2.25, 3.5);
				expectWay(actor, way + 0.5 * 2.5 * 0.5, "interrupted fade");
			}
		}

		void testRootMotionSettings()
		{
			//only up and down
			Walker standing(0.0, 0.0);
			Actor inPlace(standing, RootMotionMode::EXTRACT, true);
			inPlace.animator->play(standing.clip, makeSettings(true));
			for (double time = 0.0; time < 5.0; time += 0.0171) inPlace.evaluate(time);
			check(inPlace.motionCount == 0, "a clip that stays in place moves the character");

			Walker walker(1.4, 0.8);
			Actor removed(walker, RootMotionMode::REMOVE, true);
			removed.animator->play(walker.clip, makeSettings(true));
			Vector<Matrix> start = removed.evaluate(0.0);
			Vector<Matrix> later = removed.evaluate(1.0);
			check(removed.motionCount == 0, "removed root motion moves the character");
			check(std::abs(start[1].m[0][3] - later[1].m[0][3]) < 1e-5 && std::abs(start[1].m[2][3] - later[1].m[2][3]) < 1e-5, "root motion is not removed");
			check(std::abs(start[1].m[1][3] - later[1].m[1][3]) > 1e-3, "the vertical movement is removed too");

			//another bone, one that doesn't exist, and changing the mode while a clip plays
			RootMotionSettings settings;
			settings.mode = RootMotionMode::EXTRACT;
			settings.boneName = "bone0";
			Actor actor(walker, RootMotionMode::KEEP);
			actor.animator->play(walker.clip, makeSettings(false));
			actor.evaluate(0.0);
			check(actor.animator->setRootMotion(settings), "a bone is not found");
			actor.evaluate(0.5);
			check(actor.motionCount == 0, "the armature moves the character");
			settings.boneName = "pelvis";
			check(!actor.animator->setRootMotion(settings), "a bone that doesn't exist was accepted");
			settings.boneName = "bone1";
			check(actor.animator->setRootMotion(settings), "a bone is not found");
			actor.evaluate(1.0);
			glm::dvec3 way = walker.getPosition(1.0) - walker.getPosition(0.5);
			expectPlace(actor, { { { 1.0, 0.0, 0.0, way.x }, { 0.0, 1.0, 0.0, 0.0 }, { 0.0, 0.0, 1.0, way.z } } }, 1e-5, "root motion that was turned on later");
		}

		//the pose of the only skeleton at a time of the clock, after the calls in setUp
		template<typename Function>
		Vector<mat3x4p> evaluateNew(Fader& fader, double time, const Function& setUp)
		{
			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(fader.skeleton, fader.skin);
			setUp(animator.get());
			return world.evaluate(time);
		}

		void testMixes()
		{
			Fader fader;
			auto playMix = [&](Animator* animator, float first, float second, const PlaySettings& settings)
			{
				const MixEntry entries[] = { { fader.first.get(), first, 0.f }, { fader.second.get(), second, 0.f } };
				return animator->playMix(entries, 2, settings);
			};

			for (bool loop : { false, true })
			{
				for (double time : { 0.0, 0.7, 3.999, 4.0, 11.3 })
				{
					const PlaySettings settings = makeSettings(loop, 1.3f, 0.2f);
					Vector<mat3x4p> alone = evaluateNew(fader, time, [&](Animator* animator) { animator->play(fader.first, settings); });
					check(areIdentical(evaluateNew(fader, time, [&](Animator* animator) { playMix(animator, 2.f, 0.f, settings); }), alone), "a clip with a weight of 0 is visible");
				}
			}
			for (float weight : { 0.25f, 0.5f, 0.9f })
			{
				Vector<mat3x4p> matrices = evaluateNew(fader, 1.5, [&](Animator* animator) { playMix(animator, 3.f * (1.f - weight), 3.f * weight, PlaySettings()); });
				expectMatrix(matrices, Fader::blend(Fader::getFirst(1.5), Fader::getSecond(1.5), weight), "average of two clips");
			}

			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(fader.skeleton, fader.skin);
			check(playMix(animator, 1.f, 3.f, PlaySettings()) && animator->getClipCount() == 2 && animator->getClip(1) == fader.second.get() && animator->getClip(2) == nullptr, "wrong clips");
			check(!playMix(animator, 0.f, 0.f, PlaySettings()) && animator->getClipCount() == 2, "a mix without weights was accepted");
			auto expectWeight = [&](double time, double weight, const char* what)
			{
				expectMatrix(world.evaluate(time), Fader::blend(Fader::getFirst(time), Fader::getSecond(time), weight), what);
			};
			expectWeight(0.5, 0.75, "before the weights change");
			const float weights[] = { 6.f, 2.f };
			animator->setMixWeights(weights, 2, 1.f);
			expectWeight(0.75, 0.625, "while the weights fade");
			//from where they are
			const float reversed[] = { -1.f, 0.1f };
			animator->setMixWeights(reversed, 2, 0.5f);
			expectWeight(1.0, 0.8125, "a second change");
			expectWeight(1.25, 1.0, "a negative weight");
			const float none[] = { 0.f, 0.f };
			animator->setMixWeights(none, 2, 0.f);
			expectWeight(1.5, 1.0, "weights of 0 change something");
			animator->setMixWeights(weights, 2, 0.f);
			expectWeight(1.75, 0.25, "without a fade");
			expectWeight(0.5, 0.25, "clock set back");

			//faded in like a single clip
			animator->play(fader.first, makeSettings(false, 0.f, 1.f));
			world.evaluate(2.0);
			playMix(animator, 1.f, 1.f, makeSettings(false, 1.f, 0.f, 0.5f));
			Vector<mat3x4p> middle = world.evaluate(2.25);
			const double x = 0.5 * 1.0 + 0.25 * 0.25;
			if (middle.size() != 1 || !(std::abs(middle[0].rows[0].w - x) < 1e-6) || !(std::abs(middle[0].rows[2].w - 0.25) < 1e-6)) fail("half way into a mix");
		}

		//clips of different lengths that move along an axis each, from 0 to 1 in every loop
		struct Phases
		{
			Phases()
				:skeleton(makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) })),
				skin(makeSkin(skeleton)),
				animator(world.createAnimator(skeleton, skin))
			{
				for (int axis = 0; axis < 3; ++axis)
				{
					vec3p end(0.f);
					end[axis] = 1.f;
					ClipBuilder builder;
					builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, getDuration(axis) }, { 0, 0, 0, end.x, end.y, end.z });
					clips.push_back(builder.create(skeleton, getDuration(axis)));
				}
			}

			static float getDuration(int axis) { return axis == 0 ? 1.f : axis == 1 ? 1.75f : 0.6f; }

			World world;
			RCObjectPtr<Skeleton> skeleton;
			RCObjectPtr<Skin> skin;
			RCObjectPtr<Animator> animator;
			Vector<RCObjectPtr<AnimationClip>> clips;
			mat3x4p matrix;
		};

		void testMixPhases()
		{
			Phases phases;
			const float offsets[] = { 0.125f, 0.f, 0.3f };
			double weights[] = { 0.5, 0.3, 0.2 };
			double phase = 0.075;
			double clock = 0.0;
			double speed = 1.0;

			//follows the clock in small steps, while the weights change linearly
			auto advance = [&](double seconds, const Vector<double>& target, double fadeDuration, const char* what)
			{
				constexpr int STEP_COUNT = 2000;
				const Vector<double> start = { weights[0], weights[1], weights[2] };
				for (int step = 0; step < STEP_COUNT; ++step)
				{
					const double middle = seconds * (step + 0.5) / STEP_COUNT;
					double loopsPerSecond = 0.0;
					for (int i = 0; i < 3; ++i)
					{
						const double t = fadeDuration > 0.0 ? std::min(middle / fadeDuration, 1.0) : 1.0;
						loopsPerSecond += (start[i] + (target[i] - start[i]) * t) / Phases::getDuration(i);
					}
					phase += loopsPerSecond * speed * seconds / STEP_COUNT;
				}
				for (int i = 0; i < 3; ++i) weights[i] = start[i] + (target[i] - start[i]) * (fadeDuration > 0.0 ? std::min(seconds / fadeDuration, 1.0) : 1.0);
				clock += seconds;
				Vector<mat3x4p> matrices = phases.world.evaluate(clock);
				if (matrices.size() == 1) phases.matrix = matrices[0];
				for (int i = 0; i < 3; ++i)
				{
					const double expected = phase + offsets[i] - std::floor(phase + offsets[i]);
					if (!(std::abs(phases.matrix.rows[i].w - weights[i] * expected) < 2e-5)) fail("%s: clip %d has phase %f instead of %f", what, i, phases.matrix.rows[i].w / weights[i], expected);
				}
				const double time = (phase + offsets[0] - std::floor(phase + offsets[0])) * Phases::getDuration(0);
				if (!(std::abs(phases.animator->getTime() - time) < 2e-5)) fail("%s: time %f instead of %f", what, phases.animator->getTime(), time);
			};
			auto setWeights = [&](const Vector<double>& target, double fadeDuration)
			{
				const float values[] = { float(target[0]), float(target[1]), float(target[2]) };
				phases.animator->setMixWeights(values, 3, float(fadeDuration));
			};

			MixEntry entries[3];
			for (int i = 0; i < 3; ++i) entries[i] = { phases.clips[i].get(), float(weights[i]), offsets[i] };
			phases.animator->playMix(entries, 3, makeSettings(true, 1.f, 0.2f));
			const Vector<double> first = { weights[0], weights[1], weights[2] };
			const Vector<double> second = { 0.1, 0.2, 0.7 };
			const Vector<double> third = { 0.25, 0.7, 0.05 };
			advance(0.3, first, 0.0, "constant weights");
			advance(5.03, first, 0.0, "several loops");
			setWeights(second, 0.5);
			advance(0.2, second, 0.5, "during a fade");
			const Vector<double> between = { weights[0], weights[1], weights[2] };
			setWeights(third, 0.75);
			advance(0.4, third, 0.75, "interrupted fade");
			phases.animator->setSpeed(-1.5f);
			speed = -1.5;
			advance(0.6, third, 0.35, "speed changed during a fade");
			advance(3.0, third, 0.0, "backwards");
			phases.animator->setTime(0.35f);
			phase = 0.35 - offsets[0];
			phases.animator->setSpeed(0.5f);
			speed = 0.5;
			advance(1.7, third, 0.0, "after seeking");
			setWeights(first, 1.0);
			advance(3.1, first, 1.0, "a whole fade in one step");

			//a pose has no loops, the other clip keeps its speed and gives the time
			ClipBuilder builder;
			builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::STEP, { 0.f }, { 0, 0, 4 });
			RCObjectPtr<AnimationClip> pose = builder.create(phases.skeleton, 0.f);
			const MixEntry withPose[] = { { pose.get(), 1.f, 0.f }, { phases.clips[1].get(), 1.f, 0.f } };
			phases.animator->playMix(withPose, 2, makeSettings(true));
			mat3x4p matrix = phases.world.evaluate(clock + 0.875)[0];
			check(std::abs(matrix.rows[1].w - 0.25f) < 1e-5f && std::abs(matrix.rows[2].w - 2.f) < 1e-5f && std::abs(phases.animator->getTime() - 0.875f) < 1e-5f, "a mix with a pose");
		}

		void testBoneMasks()
		{
			Vector<BoneTransform> rest(6, makeTransform(vec3p(1.f)));
			RCObjectPtr<Skeleton> skeleton = makeSkeleton({ INVALID_BONE, 0, 1, 2, 1, INVALID_BONE }, rest);
			auto expectWeights = [this](BoneMask* mask, const Vector<float>& expected, const char* what)
			{
				if (mask == nullptr) return fail("%s: no mask", what);
				for (size_t i = 0; i < expected.size(); ++i)
				{
					if (mask->getWeight(i) != expected[i]) fail("%s: bone %zu has a weight of %f instead of %f", what, i, mask->getWeight(i), expected[i]);
				}
			};
			//in any order
			const char* names[] = { "bone3", "bone1" };
			const float weights[] = { 3.f, 0.5f };
			expectWeights(own(createBoneMask(skeleton, names, weights, 2)).get(), { 0.f, 0.5f, 0.5f, 1.f, 0.5f, 0.f }, "weights");
			expectWeights(own(createBoneMask(skeleton, names, nullptr, 1)).get(), { 0.f, 0.f, 0.f, 1.f, 0.f, 0.f }, "without weights");
			expectWeights(own(createBoneMask(skeleton, names, nullptr, 0)).get(), { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f }, "without names");
			const char* missing[] = { "bone1", "tail" };
			check(own(createBoneMask(skeleton, missing, nullptr, 2)).get() == nullptr, "a bone that doesn't exist was accepted");

			Fader fader;
			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(fader.skeleton, fader.skin);
			RCObjectPtr<BoneMask> mask = own(createBoneMask(skeleton, names, nullptr, 2));
			check(animator->addLayer(LayerMode::OVERRIDE, mask, 1.f) == Animator::INVALID_LAYER && animator->getLayerCount() == 1, "the mask of another skeleton was accepted");
		}

		void testLayers()
		{
			//only the bones of the mask change, and not at all with a weight of 0
			Crowd crowd(4, 12, 4);
			const char* name = "bone20";
			RCObjectPtr<BoneMask> mask = own(createBoneMask(crowd.skeleton, &name, nullptr, 1));
			for (size_t i = 0; i < 4; ++i)
			{
				Animator* animator = crowd.animators[i].get();
				animator->play(crowd.clips[0], PlaySettings());
				if (i == 0) continue;
				uint32_t layer = animator->addLayer(i == 3 ? LayerMode::ADDITIVE : LayerMode::OVERRIDE, i == 1 ? nullptr : mask.get(), i == 1 ? 0.f : 1.f);
				check(layer == 1 && animator->getClipCount(layer) == 0, "wrong index of a layer");
				animator->play(crowd.clips[1], PlaySettings(), layer);
				check(animator->getClip(0, layer) == crowd.clips[1].get() && animator->getClip() == crowd.clips[0].get(), "wrong clip of a layer");
			}
			for (double time : { 0.1, 0.9, 5.3 })
			{
				Vector<mat3x4p> matrices = crowd.evaluate(time);
				auto isSame = [&](size_t animator, size_t bone) { return memcmp(&matrices[bone], &matrices[animator * Crowd::BONE_COUNT + bone], sizeof(mat3x4p)) == 0; };
				size_t maskedCount = 0;
				for (size_t bone = 0; bone < Crowd::BONE_COUNT; ++bone)
				{
					const bool isMasked = mask->getWeight(bone) != 0.f;
					maskedCount += isMasked;
					if (!isSame(1, bone)) fail("a layer without weight changes bone %zu", bone);
					for (size_t animator : { 2, 3 })
					{
						if (isSame(animator, bone) == isMasked) fail("the layer of animator %zu %s bone %zu", animator, isMasked ? "doesn't change" : "changes", bone);
					}
				}
				check(maskedCount > 1 && maskedCount < Crowd::BONE_COUNT, "the mask has all bones or only one");
			}

			Fader fader;
			const char* bone = "bone0";
			const float half = 0.5f;
			RCObjectPtr<BoneMask> halfMask = own(createBoneMask(fader.skeleton, &bone, &half, 1));
			struct Case { BoneMask* mask; float weight; double expected; };
			for (const Case& test : { Case{ nullptr, 1.f, 1.0 }, Case{ nullptr, 0.3f, 0.3 }, Case{ halfMask.get(), 1.f, 0.5 }, Case{ halfMask.get(), 0.5f, 0.25 } })
			{
				Vector<mat3x4p> matrices = evaluateNew(fader, 1.0, [&](Animator* animator)
				{
					animator->play(fader.first, PlaySettings());
					animator->play(fader.second, makeSettings(true, 1.f, 0.5f), animator->addLayer(LayerMode::OVERRIDE, test.mask, test.weight));
				});
				expectMatrix(matrices, Fader::blend(Fader::getFirst(1.0), Fader::getSecond(1.5), test.expected), "weight of a layer");
			}

			//the first clip has no scale. What it doesn't animate stays as it is, also when its fade is interrupted by a clip without scale
			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(fader.skeleton, fader.skin);
			animator->play(fader.second, PlaySettings());
			const uint32_t layer = animator->addLayer(LayerMode::OVERRIDE, nullptr, 1.f);
			animator->play(fader.first, PlaySettings(), layer);
			BoneTransform expected = Fader::getFirst(1.0);
			expected.scale = vec3p(2.f);
			expectMatrix(world.evaluate(1.0), toMatrix(expected), "a layer without scale");
			ClipBuilder builder;
			builder.add(0, ChannelPath::ROTATION, ChannelInterpolation::STEP, { 0.f }, { 0, 0, 0, 1 });
			RCObjectPtr<AnimationClip> onlyRotation = builder.create(fader.skeleton, 1.f);
			animator->play(onlyRotation, makeSettings(true), layer);
			world.evaluate(1.5);
			animator->play(nullptr, makeSettings(true, 1.f, 0.f, 1.f), layer);
			world.evaluate(1.75);
			animator->play(onlyRotation, makeSettings(true, 1.f, 0.f, 1.f), layer);
			for (double time : { 1.75, 2.0, 2.5, 3.0 })
			{
				mat3x4p matrix = world.evaluate(time)[0];
				check(std::abs(matrix.rows[1].w - 2.0 * time) < 1e-5 && std::abs(matrix.rows[2].w - 1.f) < 1e-6f, "a layer holds a position that it doesn't animate");
			}

			//nothing is evaluated while everything stands
			animator->setSpeed(0.f);
			animator->setSpeed(0.f, layer);
			world.evaluate(4.0);
			check(world.evaluate(5.0).empty(), "a held pose is evaluated again");
			animator->setLayerWeight(layer, 0.5f, 0.f);
			check(world.evaluate(5.0).size() == 1, "a new weight is not evaluated");
		}

		void testAdditiveLayers()
		{
			Fader fader;
			auto evaluate = [&](AnimationClip* base, float baseTime, const PlaySettings& settings, float weight, double time)
			{
				return evaluateNew(fader, time, [&](Animator* animator)
				{
					animator->play(base, makeSettings(false, 0.f, baseTime));
					check(animator->play(fader.first, settings, animator->addLayer(LayerMode::ADDITIVE, nullptr, weight)), "an additive clip is refused");
				});
			};
			//on top of its own reference a clip looks like it does alone, what it doesn't animate stays
			for (double time : { 0.0, 0.4, 2.7 })
			{
				expectMatrix(evaluate(fader.first, 0.f, PlaySettings(), 1.f, time), toMatrix(Fader::getFirst(time)), "clip on top of its first frame");
				PlaySettings settings;
				settings.referenceTime = 1.5f;
				expectMatrix(evaluate(fader.first, 1.5f, settings, 1.f, time), toMatrix(Fader::getFirst(time)), "clip on top of another frame");
				settings.referenceClip = fader.second.get();
				BoneTransform expected = Fader::getFirst(time);
				expected.scale = vec3p(2.f);
				expectMatrix(evaluate(fader.second, 1.5f, settings, 1.f, time), toMatrix(expected), "clip on top of the frame of another clip");
			}
			//a reference that nothing else plays
			Fader copy;
			PlaySettings fromSecond;
			fromSecond.referenceClip = copy.second.get();
			fromSecond.referenceTime = 1.5f;
			BoneTransform onCopy = Fader::getFirst(0.7);
			onCopy.scale = vec3p(2.f);
			expectMatrix(evaluate(fader.second, 1.5f, fromSecond, 1.f, 0.7), toMatrix(onCopy), "clip on top of the frame of a clip that isn't played");

			//rotations around different axes
			Crowd crowd(4, 15, 2);
			for (const RCObjectPtr<Animator>& animator : crowd.animators) animator->play(crowd.clips[0], makeSettings(true, 0.f, 0.25f));
			PlaySettings sameFrame;
			sameFrame.referenceTime = 0.25f;
			crowd.animators[0]->play(crowd.clips[0], sameFrame, crowd.animators[0]->addLayer(LayerMode::ADDITIVE, nullptr, 1.f));
			crowd.animators[1]->play(crowd.clips[0], PlaySettings());
			for (double time : { 0.3, 1.9 })
			{
				Vector<mat3x4p> matrices = crowd.evaluate(time);
				Vector<mat3x4p> onReference, alone;
				onReference.assign(matrices.begin(), matrices.begin() + Crowd::BONE_COUNT);
				alone.assign(matrices.begin() + Crowd::BONE_COUNT, matrices.end());
				double difference = getDifference(onReference, alone);
				if (!(difference < 2e-5)) fail("60 bones on top of their own reference differ by %g", difference);
			}

			//half of the way, on top of another pose
			BoneTransform expected = Fader::getSecond(2.0);
			expected.rotation = expected.rotation * rotateZ(20.f);
			expected.translation.x += 1.f;
			expectMatrix(evaluate(fader.second, 2.f, PlaySettings(), 0.5f, 2.0), toMatrix(expected), "half of an additive clip");

			//scales are added too, and nothing changes while the clip is at its reference
			Vector<mat3x4p> matrices = evaluateNew(fader, 3.0, [&](Animator* animator)
			{
				animator->play(fader.first, makeSettings(false, 0.f, 1.f));
				PlaySettings settings;
				settings.referenceClip = fader.first.get();
				settings.referenceTime = 100.f; //its end
				animator->play(fader.second, settings, animator->addLayer(LayerMode::ADDITIVE, nullptr, 0.5f));
			});
			//the first clip has no scale, so its reference is the rest pose
			expected = Fader::getFirst(1.0);
			expected.rotation = expected.rotation * rotateZ(0.5f * (20.f - 110.f));
			expected.translation += 0.5f * (vec3p(0.f, 6.f, 1.f) - vec3p(4.f, 0.f, 0.f));
			expected.scale = vec3p(1.5f);
			expectMatrix(matrices, toMatrix(expected), "scale and a reference time after the end");

			RCObjectPtr<Skeleton> other = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) }, "other");
			RCObjectPtr<AnimationClip> otherClip = ClipBuilder().create(other, 1.f);
			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(fader.skeleton, fader.skin);
			PlaySettings settings;
			settings.referenceClip = otherClip.get();
			const uint32_t layer = animator->addLayer(LayerMode::ADDITIVE, nullptr, 1.f);
			check(!animator->play(fader.first, settings, layer) && animator->getClip(0, layer) == nullptr, "the reference of another skeleton was accepted");
		}

		void testLayerFades()
		{
			//the layer shows z = 5 on top of z = 0, so z / 5 is how much of it is visible
			RCObjectPtr<Skeleton> skeleton = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) });
			RCObjectPtr<Skin> skin = makeSkin(skeleton);
			ClipBuilder builder;
			builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::STEP, { 0.f }, { 0, 0, 5 });
			RCObjectPtr<AnimationClip> clip = builder.create(skeleton, 0.3f);
			ClipBuilder groundBuilder;
			groundBuilder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::STEP, { 0.f }, { 0, 0, 0 });
			RCObjectPtr<AnimationClip> ground = groundBuilder.create(skeleton, 1.f);

			for (LayerMode mode : { LayerMode::OVERRIDE, LayerMode::ADDITIVE })
			{
				World world;
				RCObjectPtr<Animator> animator = world.createAnimator(skeleton, skin);
				animator->play(ground, makeSettings(true, 0.f));
				const uint32_t layer = animator->addLayer(mode, nullptr, 1.f);
				float last = 0.f;
				auto getVisible = [&](double time)
				{
					Vector<mat3x4p> matrices = world.evaluate(time);
					if (!matrices.empty()) last = matrices[0].rows[2].w / 5.f;
					return double(last);
				};
				auto expectVisible = [&](double time, double expected, const char* what)
				{
					const double visible = getVisible(time);
					if (!(std::abs(visible - expected) < 2e-5)) fail("%s: %f instead of %f at %.3f s", what, visible, expected, time);
				};
				auto play = [&](const PlaySettings& settings)
				{
					PlaySettings withReference = settings;
					withReference.referenceClip = ground.get();
					animator->play(clip, withReference, layer);
				};
				auto clamp = [](double value) { return std::min(std::max(value, 0.0), 1.0); };

				//shorter than its two fades together, and longer
				for (float fade : { 0.25f, 0.05f, 0.f })
				{
					for (float speed : { 1.f, -0.5f })
					{
						world.evaluate(1.0);
						play(makeSettings(false, speed, speed < 0.f ? 0.3f : 0.f, fade));
						const double length = 0.3 / std::abs(speed);
						for (int i = 0; i <= 140; ++i)
						{
							const double time = i * 0.005 + 0.0001;
							const double expected = fade > 0.f ? clamp(time / fade) * clamp((length - time) / fade) : time < length ? 1.0 : 0.0;
							expectVisible(1.0 + time, expected, "one shot");
						}
					}
				}
				check(world.evaluate(10.0).empty() && world.evaluate(11.0).empty(), "a layer that has ended is evaluated");

				//held at its end, faded by the weight of the layer and stopped
				PlaySettings settings = makeSettings(false, 1.f, 0.f, 0.25f);
				settings.holdAtEnd = true;
				play(settings);
				expectVisible(11.125, 0.5, "fading in");
				expectVisible(13.0, 1.0, "held at the end");
				animator->setLayerWeight(layer, 0.2f, 0.5f);
				expectVisible(13.25, 0.6, "the weight fades");
				animator->setLayerWeight(layer, 2.f, 0.5f);
				expectVisible(13.5, 0.8, "the weight turns around");
				expectVisible(14.0, 1.0, "the weight is limited");
				animator->stopLayer(layer, 0.5f);
				check(animator->getClip(0, layer) == nullptr, "a stopped layer has a clip");
				expectVisible(14.25, 0.5, "stopping");
				play(makeSettings(true, 1.f, 0.f, 0.5f));
				expectVisible(14.25, 0.5, "played while it stops");
				expectVisible(14.5, 0.75, "from there to the clip");
				expectVisible(15.0, 1.0, "the clip loops");
				animator->stopLayer(layer, 0.f);
				expectVisible(15.0, 0.0, "stopped at once");

				//other speeds while a clip fades out at its end
				play(makeSettings(false, 1.f, 0.f, 0.1f));
				expectVisible(15.25, 0.5, "half of the end");
				animator->setSpeed(0.1f, layer);
				expectVisible(15.25, 0.5, "slower");
				expectVisible(15.5, 0.25, "half of the slow rest");
				animator->setSpeed(-1.f, layer);
				expectVisible(15.5, 0.25, "backwards");
				expectVisible(15.5 + 0.5 * 0.275, 0.125, "half of the way back");
				expectVisible(16.0, 0.0, "at the start");
				animator->setSpeed(1.f, layer);
				expectVisible(16.1, 0.0, "a clip that has ended comes back");
				animator->setTime(0.f, layer);
				expectVisible(16.2, 1.0, "after seeking");
				expectVisible(16.35, 0.5, "it ends again");
			}
		}

		void testLayerChanges()
		{
			constexpr size_t ANIMATOR_COUNT = 40;
			Crowd crowd(4, 13, ANIMATOR_COUNT);
			Random random(14);
			double time = 0.0;
			Vector<mat3x4p> last = crowd.evaluate(time);
			double largest = 0.0;
			double largestAfter = 0.0;
			for (int i = 0; i < 400; ++i)
			{
				for (size_t k = 0; k < 15; ++k) crowd.changeRandomLayer(random);
				largest = std::max(largest, getDifference(last, crowd.evaluate(time)));
				largestAfter = std::max(largestAfter, getDifference(last, crowd.evaluate(time + 1e-6)));
				time += random.range(0.f, 0.15f);
				last = crowd.evaluate(time);
			}
			if (!(largest < 2e-4)) fail("poses jump by %g when something changes", largest);
			if (!(largestAfter < 5e-3)) fail("poses jump by %g after something changed", largestAfter);
			size_t layerCount = 0;
			for (const RCObjectPtr<Animator>& animator : crowd.animators) layerCount += animator->getLayerCount();
			check(layerCount == 4 * ANIMATOR_COUNT, "not all animators have four layers");
		}

		void testRootMotionMixes()
		{
			//the run takes half of the time of the walk
			constexpr double RUN_DURATION = 0.5 * Walker::DURATION;
			Walker walker(1.0, 0.0);
			Walker runner(4.0, 0.0);
			RCObjectPtr<AnimationClip> run = runner.createClip(walker.skeleton, RUN_DURATION);
			//way per loop * loops per second
			auto getSpeed = [](double weight) { return ((1.0 - weight) * 1.0 + weight * 4.0) * ((1.0 - weight) * 1.0 + weight * 2.0); };
			auto integrate = [&](double from, double to)
			{
				double sum = 0.0;
				for (int i = 0; i < 1000; ++i) sum += getSpeed(from + (to - from) * (i + 0.5) / 1000.0) / 1000.0;
				return sum;
			};
			for (double step : { 0.0171, 0.1, 10.0 })
			{
				auto advance = [step](Actor& actor, double from, double to)
				{
					for (double time = from; time < to; time += step) actor.evaluate(time);
					actor.evaluate(to);
				};
				auto expectWay = [this](Actor& actor, double expected, const char* what)
				{
					expectPlace(actor, { { { 1.0, 0.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0, 0.0 }, { 0.0, 0.0, 1.0, expected } } }, 2e-4, what);
				};

				Actor actor(walker, RootMotionMode::EXTRACT);
				const MixEntry entries[] = { { walker.clip.get(), 3.f, 0.f }, { run.get(), 1.f, 0.4f } };
				actor.animator->playMix(entries, 2, PlaySettings());
				advance(actor, 0.0, 6.0);
				double way = 6.0 * getSpeed(0.25);
				expectWay(actor, way, "constant weights");
				const float weights[] = { 0.f, 1.f };
				actor.animator->setMixWeights(weights, 2, 0.8f);
				advance(actor, 6.0, 6.4);
				expectWay(actor, way + 0.4 * integrate(0.25, 0.625), "half of the fade");
				advance(actor, 6.4, 8.0);
				way += 0.8 * integrate(0.25, 1.0) + 1.2 * getSpeed(1.0);
				expectWay(actor, way, "after the fade");
				actor.evaluate(6.4);
				advance(actor, 6.4, 8.0);
				expectWay(actor, way, "back and forward again");
				actor.animator->play(nullptr, makeSettings(true, 1.f, 0.f, 0.5f));
				advance(actor, 8.0, 9.0);
				expectWay(actor, way + 0.25 * getSpeed(1.0), "faded to the rest pose");

				//layers don't move the character, their clips move the hips
				Actor standing(walker, RootMotionMode::EXTRACT);
				standing.animator->play(walker.clip, PlaySettings(), standing.animator->addLayer(LayerMode::OVERRIDE, nullptr, 1.f));
				advance(standing, 0.0, 1.0);
				check(standing.motionCount == 0, "a layer moves the character");
				if (!(std::abs(standing.pose[1].rows[2].w - walker.getPosition(1.0).z) < 1e-5)) fail("the hips of a layer are at %f", standing.pose[1].rows[2].w);
			}

			//paths that turn: a clip mixed with itself is the clip
			Walker turning(1.4, 1.7);
			const Matrix loop = turning.getLoop(true);
			Matrix tenLoops = IDENTITY;
			for (int i = 0; i < 10; ++i) tenLoops = multiply(tenLoops, loop);
			Walker sharper(2.0, -3.0);
			RCObjectPtr<AnimationClip> other = sharper.createClip(turning.skeleton, 0.9);
			Vector<Matrix> places;
			for (double step : { 0.0171, 0.25, 13.0 })
			{
				Actor same(turning, RootMotionMode::EXTRACT, true);
				const MixEntry twice[] = { { turning.clip.get(), 1.f, 0.f }, { turning.clip.get(), 1.f, 0.f } };
				same.animator->playMix(twice, 2, PlaySettings());
				Actor mixed(turning, RootMotionMode::EXTRACT, true);
				const MixEntry entries[] = { { turning.clip.get(), 1.f, 0.f }, { other.get(), 2.f, 0.f } };
				mixed.animator->playMix(entries, 2, PlaySettings());
				for (Actor* actor : { &same, &mixed })
				{
					for (double time = 0.0; time < 13.0; time += step) actor->evaluate(time);
					actor->evaluate(13.0);
				}
				expectPlace(same, tenLoops, 5e-5, "a clip mixed with itself");
				places.push_back(mixed.place);
				if (!(getDifference(places[0], mixed.place) < 2e-3)) fail("a mix that turns depends on the steps: %g", getDifference(places[0], mixed.place));
				mixed.evaluate(0.0);
				if (step == 13.0) expectPlace(mixed, IDENTITY, 1e-5, "a mix that turns, back at the start");
			}
		}

		//Figures with two bones that move on circles, so that they can only move by a certain distance per second. Keeps what every one of them shows
		struct Party
		{
			struct Figure
			{
				RCObjectPtr<Animator> animator;
				uint32_t pose;
				Matrix movement; //by root motion
			};

			struct Circle
			{
				double radius;
				double centerX;
				double duration;

				glm::dvec3 getPosition(double time) const
				{
					const double angle = glm::two_pi<double>() * time / duration;
					return glm::dvec3(centerX + radius * glm::cos(angle), radius * glm::sin(angle), 0.0);
				}
				double getSpeed() const { return glm::two_pi<double>() * radius / duration; }
			};

			static constexpr Circle WALK = { 1.0, 0.0, 1.0 };
			static constexpr Circle RUN = { 1.0, 0.5, 0.8 };
			static constexpr Circle WAVE = { 0.4, 0.0, 0.7 }; //of the second bone
			static constexpr double STRIDE = 2.0; //per second
			//between the samples of the circles, and by float
			static constexpr double TOLERANCE = 0.004;

			explicit Party(uint32_t maxUniquePoses, float speedTolerance = 0.1f)
				:world(1),
				skeleton(makeSkeleton({ INVALID_BONE, 0 }, { makeTransform(vec3p(0.f)), makeTransform(vec3p(0.f)) })),
				skin(makeSkin(skeleton)),
				walk(createCircle(WALK, 0)),
				run(createCircle(RUN, 0)),
				wave(createCircle(WAVE, 1)),
				group(createGroup(maxUniquePoses, speedTolerance))
			{
				ClipBuilder builder;
				builder.add(0, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 1.f }, { 0, 0, 0, 0, 0, float(STRIDE) });
				stride = builder.create(skeleton, 1.f);
			}

			RCObjectPtr<AnimationClip> createCircle(const Circle& circle, uint32_t bone)
			{
				Vector<float> times, values;
				const int count = int(glm::round(circle.duration * 60.0));
				for (int i = 0; i <= count; ++i)
				{
					times.push_back(float(circle.duration * i / count));
					append(values, vec3p(circle.getPosition(circle.duration * i / count)));
				}
				ClipBuilder builder;
				builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, times, values);
				return builder.create(skeleton, float(circle.duration));
			}

			RCObjectPtr<SkinningGroup> createGroup(uint32_t maxUniquePoses, float speedTolerance = 0.1f)
			{
				SkinningGroupSettings settings;
				settings.maxUniquePoses = maxUniquePoses;
				settings.speedTolerance = speedTolerance;
				return own(world.system->createSkinningGroup(settings));
			}

			//whose members never share
			RCObjectPtr<SkinningGroup> createGroupWithRates(float updateRate, float minUpdateRate)
			{
				SkinningGroupSettings settings;
				settings.maxUniquePoses = 0;
				settings.updateRate = updateRate;
				settings.minUpdateRate = minUpdateRate;
				return own(world.system->createSkinningGroup(settings));
			}

			bool isEvaluated(size_t figure) const { return evaluated.count(figures[figure].pose) > 0; }

			Animator* add(AnimationClip* clip, const PlaySettings& settings, SkinningGroup* group)
			{
				Skin* skins[] = { skin.get() };
				figures.push_back({ own(world.system->createAnimator(skeleton, skins, 1, skeleton.get())), uint32_t(-1), IDENTITY });
				Animator* animator = figures.back().animator.get();
				animator->setSkinningGroup(group);
				if (clip != nullptr) animator->play(clip, settings);
				return animator;
			}

			void remove(size_t index)
			{
				std::swap(figures[index], figures.back());
				figures.pop_back();
			}

			//returns how many poses were evaluated
			size_t update(float seconds)
			{
				const AnimationUpdateResult result = world.update(seconds);
				auto getFigure = [&](Animator* animator) -> Figure&
				{
					return *std::find_if(figures.begin(), figures.end(), [&](const Figure& figure) { return figure.animator.get() == animator; });
				};
				for (size_t i = 0; i < result.unusedPoseCount; ++i) poses[result.unusedPoses[i]].clear();
				for (size_t i = 0; i < result.changedAnimatorCount; ++i) getFigure(result.changedAnimators[i].animator).pose = result.changedAnimators[i].pose;
				for (size_t i = 0; i < result.rootMotionCount; ++i)
				{
					Matrix& movement = getFigure(result.rootMotions[i].animator).movement;
					movement = multiply(movement, toMatrix(result.rootMotions[i]));
				}
				evaluated.clear();
				for (size_t i = 0; i < result.poseCount; ++i)
				{
					const PoseUpdate& update = result.poses[i];
					evaluated.insert(update.pose);
					if (poses.size() <= update.pose) poses.resize(update.pose + 1);
					poses[update.pose].assign(update.jointMatrices, update.jointMatrices + update.jointCount);
				}
				return result.poseCount;
			}

			size_t evaluate(double time)
			{
				world.system->setPlaying(false);
				world.system->setTime(time);
				return update(0.f);
			}

			//false when its pose is unused or was never evaluated
			bool isShown(size_t figure) const { return figures[figure].pose < poses.size() && poses[figures[figure].pose].size() == 2; }
			glm::dvec3 getPosition(size_t figure, size_t bone = 0) const { return ::getPosition(poses[figures[figure].pose][bone]); }
			Vector<glm::dvec3> getPositions() const
			{
				Vector<glm::dvec3> positions;
				for (size_t i = 0; i < figures.size(); ++i)
				{
					positions.push_back(getPosition(i, 0));
					positions.push_back(getPosition(i, 1));
				}
				return positions;
			}
			size_t countPoses() const
			{
				std::set<uint32_t> ids;
				for (const Figure& figure : figures) ids.insert(figure.pose);
				return ids.size();
			}

			World world;
			RCObjectPtr<Skeleton> skeleton;
			RCObjectPtr<Skin> skin;
			RCObjectPtr<AnimationClip> walk;
			RCObjectPtr<AnimationClip> run;
			RCObjectPtr<AnimationClip> wave;
			RCObjectPtr<AnimationClip> stride;
			RCObjectPtr<SkinningGroup> group;
			Vector<Figure> figures;
			Vector<Vector<mat3x4p>> poses; //by id
			std::set<uint32_t> evaluated; //by the last update
		};

		static double getMaxDistance(const Vector<glm::dvec3>& a, const Vector<glm::dvec3>& b)
		{
			double distance = a.size() == b.size() ? 0.0 : 1e9;
			for (size_t i = 0; i < a.size() && i < b.size(); ++i) distance = glm::max(distance, glm::length(a[i] - b[i]));
			return distance;
		}

		//the shorter way around
		static double getLoopDifference(double a, double b, double duration)
		{
			return glm::abs(a - b - glm::round((a - b) / duration) * duration);
		}

		//everyone plays one circle, without fades or layers
		void checkCircle(const Party& party, const Party::Circle& circle, const char* what)
		{
			for (size_t i = 0; i < party.figures.size(); ++i)
			{
				if (!party.isShown(i))
				{
					fail("%s: figure %zu has no pose", what, i);
					continue;
				}
				const double distance = glm::length(party.getPosition(i) - circle.getPosition(party.figures[i].animator->getTime()));
				if (!(distance < Party::TOLERANCE)) fail("%s: figure %zu is off by %g", what, i, distance);
			}
		}

		void testGroupLimits()
		{
			constexpr size_t LIMIT = 8;
			Party party(LIMIT);
			Random random(20);
			auto expectPoses = [&](size_t min, size_t max, const char* what)
			{
				const size_t count = party.countPoses();
				const AnimationStats stats = party.world.system->getStats();
				if (count < min || count > max) fail("%s: %zu poses, not %zu to %zu", what, count, min, max);
				if (stats.poseCount != count || stats.animatorCount != party.figures.size() || (stats.sharedPoseCount > 0) != (count < party.figures.size()))
				{
					fail("%s: wrong stats, %zu animators, %zu poses, %zu shared", what, stats.animatorCount, stats.poseCount, stats.sharedPoseCount);
				}
				checkCircle(party, Party::WALK, what);
			};
			auto wait = [&](int frames) { for (int i = 0; i < frames; ++i) party.update(1.f / 60.f); };

			for (size_t i = 0; i < LIMIT; ++i) party.add(party.walk, makeSettings(true, 1.f, random.range(0.f, 1.f)), party.group);
			check(party.group->getMemberCount() == LIMIT, "wrong number of members");
			wait(60);
			expectPoses(LIMIT, LIMIT, "at the limit");

			party.add(party.walk, makeSettings(true, 1.f, 0.4f), party.group);
			wait(1);
			expectPoses(LIMIT, LIMIT + 1, "one more");
			wait(40);
			expectPoses(1, LIMIT, "above the limit");
			for (int i = 0; i < 100; ++i) party.add(party.walk, makeSettings(true, 1.f, random.range(0.f, 1.f)), party.group);
			wait(1);
			expectPoses(LIMIT, LIMIT, "100 more");
			check(party.update(1.f / 60.f) == LIMIT, "poses are evaluated more than once");

			while (party.figures.size() > LIMIT * 3 / 4) party.remove(random.index(party.figures.size()));
			wait(60);
			const Vector<glm::dvec3> before = party.getPositions();
			const size_t remaining = party.countPoses();
			expectPoses(1, LIMIT * 3 / 4, "three quarters of the limit");
			party.world.system->setPlaying(false);
			party.remove(party.figures.size() - 1);
			wait(2);
			expectPoses(LIMIT * 3 / 4 - 1, LIMIT * 3 / 4 - 1, "below three quarters of the limit");
			check(remaining < LIMIT * 3 / 4 || party.figures.size() == LIMIT * 3 / 4 - 1, "nobody shared at three quarters of the limit");
			Vector<glm::dvec3> after = party.getPositions();
			after.push_back(before[before.size() - 2]);
			after.push_back(before.back());
			check(getMaxDistance(before, after) < 1e-6, "the poses changed when sharing stopped");

			Party none(0);
			for (int i = 0; i < 40; ++i) none.add(none.walk, makeSettings(true, 1.f, 0.f), none.group);
			none.update(0.1f);
			check(none.countPoses() == 40, "sharing without unique poses");
		}

		void testGroupTimes()
		{
			constexpr size_t COUNT = 60;
			for (size_t limit : { 1, 8, 25 })
			{
				Party party(uint32_t(limit), 0.1f);
				Random random(21);
				Vector<float> startTimes;
				for (size_t i = 0; i < COUNT; ++i)
				{
					startTimes.push_back(random.range(0.f, 1.f));
					party.add(party.walk, makeSettings(true, i % 2 == 0 ? 1.f : -1.f, startTimes.back()), party.group);
				}
				double maxError = 0.0;
				for (double time : { 0.0, 0.31, 7.7, 1e6 })
				{
					party.evaluate(time);
					checkCircle(party, Party::WALK, "bucket times");
					if (party.countPoses() > 2 * limit) fail("%zu poses with a limit of %zu in two directions", party.countPoses(), limit);
					for (size_t i = 0; i < COUNT; ++i)
					{
						const double expected = startTimes[i] + (i % 2 == 0 ? time : -time);
						maxError = glm::max(maxError, getLoopDifference(party.figures[i].animator->getTime(), expected, 1.0));
					}
				}
				const double halfBucket = 0.5 / double(limit);
				if (maxError > halfBucket + 1e-6 || maxError < 0.7 * halfBucket) fail("the time is off by %g, half a bucket is %g", maxError, halfBucket);
			}

			//no more buckets than 60 per second of playback
			Party slow(100, 0.f);
			for (int i = 0; i < 200; ++i) slow.add(slow.walk, makeSettings(true, 2.f, float(i) / 200.f), slow.group);
			slow.update(0.f);
			check(slow.countPoses() == 30, "wrong number of buckets");

			//speeds that are nearly the same become the same
			Party speeds(4);
			const float values[] = { 1.f, 1.04f, 0.96f, 1.f };
			for (int i = 0; i < 20; ++i) speeds.add(speeds.walk, makeSettings(true, values[i % 4], 0.f), speeds.group);
			speeds.update(0.f);
			speeds.evaluate(10.25);
			check(speeds.countPoses() == 1, "different speeds that are nearly the same don't share");
			for (int i = 0; i < 4; ++i)
			{
				check(speeds.figures[i].animator->getSpeed() == values[i], "the speed of an animator changed");
				if (!(getLoopDifference(speeds.figures[i].animator->getTime(), 10.25, 1.0) < 1e-6)) fail("at %f with the speed of all", speeds.figures[i].animator->getTime());
			}
			for (int i = 0; i < 5; ++i) speeds.add(speeds.walk, makeSettings(true, 1.2f, 0.f), speeds.group);
			speeds.update(0.f);
			check(speeds.figures.back().pose != speeds.figures.front().pose, "another speed shares");
			//all others are below the limit of their own speed
			for (int i = 0; i < 4; ++i) speeds.add(speeds.walk, makeSettings(true, 0.f, 0.f), speeds.group);
			for (int i = 0; i < 4; ++i) speeds.add(speeds.walk, makeSettings(false, 1.f, 0.f), speeds.group);
			speeds.evaluate(10.3);
			check(speeds.countPoses() == 2 + 8, "speed 0 or another loop mode shares");
		}

		void testGroupMembership()
		{
			Party party(4);
			RCObjectPtr<SkinningGroup> second = party.createGroup(4);
			Skin* skins[] = { party.skin.get() };
			const int otherKey = 0;
			std::map<uint32_t, int> kindsOfPoses;
			for (int i = 0; i < 90; ++i)
			{
				//two groups, no group, no share key, another share key, another root motion mode
				const int kind = i % 6;
				const PlaySettings settings = makeSettings(true, 1.f, 0.f);
				party.add(nullptr, settings, kind == 2 ? nullptr : kind == 1 ? second.get() : party.group.get());
				if (kind == 3 || kind == 4)
				{
					party.figures.back().animator = own(party.world.system->createAnimator(party.skeleton, skins, 1, kind == 3 ? nullptr : &otherKey));
					party.figures.back().animator->setSkinningGroup(party.group);
				}
				RootMotionSettings rootMotion;
				rootMotion.mode = kind == 5 ? RootMotionMode::REMOVE : RootMotionMode::KEEP;
				party.figures.back().animator->setRootMotion(rootMotion);
				party.figures.back().animator->play(party.walk, settings);
			}
			party.update(0.1f);
			size_t poseCounts[6] = {};
			for (size_t i = 0; i < party.figures.size(); ++i)
			{
				auto [pose, isNew] = kindsOfPoses.try_emplace(party.figures[i].pose, int(i % 6));
				if (isNew) ++poseCounts[i % 6];
				if (pose->second != int(i % 6)) fail("kinds %d and %zu share a pose", pose->second, i % 6);
			}
			const size_t expected[6] = { 1, 1, 15, 15, 1, 1 };
			for (int i = 0; i < 6; ++i)
			{
				if (poseCounts[i] != expected[i]) fail("%zu poses of kind %d", poseCounts[i], i);
			}

			//leaving a group takes a pose of its own at the same time, and both groups go on without the others
			party.world.system->setPlaying(false);
			const Vector<glm::dvec3> before = party.getPositions();
			for (size_t i = 0; i < 24; ++i) party.figures[i].animator->setSkinningGroup(i % 12 == 0 ? second.get() : nullptr);
			party.update(0.f);
			check(getMaxDistance(before, party.getPositions()) < 1e-6, "a pose changed when its group did");
			check(party.figures[0].pose == party.figures[1 + 24].pose, "a figure doesn't share in its new group");
			std::set<uint32_t> own;
			for (size_t i = 0; i < 24; ++i) if (i % 12 != 0) own.insert(party.figures[i].pose);
			check(own.size() == 22, "figures without a group share");
			check(party.update(0.f) == 0, "poses are evaluated again while stopped");
		}

		//everything that a member can do, without a jump of anyone
		void testGroupChanges()
		{
			constexpr float STEP = 1.f / 240.f;
			constexpr double MAX_SPEED = 1.1 * 1.05 * 1.1; //of the clips: their own, in steps, while they catch up
			constexpr double MIN_FADE = 0.25;
			const glm::dvec3 NOT_SHOWN(1e9);
			size_t maxPoseCount = 0;
			size_t sharedFrames = 0;
			for (uint32_t seed : { 1, 2, 3 })
			{
				Party party(16);
				Random random(seed);
				Vector<double> fadeEnds; //by figure
				double time = 0.0;
				auto getFade = [&](size_t figure)
				{
					const float duration = random.range(float(MIN_FADE), 0.4f);
					//a fade that waits for its clip takes a bit longer
					fadeEnds[figure] = glm::max(fadeEnds[figure], time + duration + 0.1);
					return duration;
				};
				auto getSpeed = [&]() { return random.index(6) != 0 ? random.range(0.96f, 1.04f) : random.range(0.91f, 1.1f); };
				auto playRandom = [&](size_t figure, bool isNew)
				{
					Party::Figure& target = party.figures[figure];
					AnimationClip* clip = random.index(10) < 7 ? party.walk.get() : party.run.get();
					target.animator->play(clip, makeSettings(random.index(5) != 0, getSpeed(), random.range(0.f, 0.7f), isNew ? 0.f : getFade(figure)));
				};
				auto add = [&]()
				{
					fadeEnds.push_back(0.0);
					party.add(nullptr, PlaySettings(), random.index(4) != 0 ? party.group.get() : nullptr);
					playRandom(party.figures.size() - 1, true);
				};
				for (int i = 0; i < 60; ++i) add();
				party.update(STEP);

				Vector<glm::dvec3> before = party.getPositions();
				for (int frame = 0; frame < 2400; ++frame)
				{
					for (int event = 0; event < 2 && random.index(12) == 0; ++event)
					{
						const size_t index = random.index(party.figures.size());
						Animator* animator = party.figures[index].animator.get();
						switch (random.index(10))
						{
						case 0:
						case 1:
						case 2:
							playRandom(index, false);
							break;
						case 3:
							animator->setSpeed(getSpeed());
							break;
						case 4:
							animator->setSkinningGroup(animator->getSkinningGroup() == nullptr ? party.group.get() : nullptr);
							break;
						case 5:
						{
							const MixEntry entries[] = { { party.walk.get(), random.range(0.1f, 1.f), 0.f }, { party.run.get(), random.range(0.1f, 1.f), random.range(0.f, 0.5f) } };
							animator->playMix(entries, 2, makeSettings(true, 1.f, 0.f, getFade(index)));
							break;
						}
						case 6:
							if (animator->getLayerCount() == 1) animator->addLayer(LayerMode::OVERRIDE, nullptr, 1.f);
							animator->play(party.wave, makeSettings(random.index(2) != 0, 1.f, 0.f, getFade(index)), 1);
							break;
						case 7:
							if (animator->getLayerCount() > 1) animator->stopLayer(1, getFade(index));
							break;
						case 8:
							if (animator->getLayerCount() > 1) animator->setLayerWeight(1, random.index(3) != 0 ? 0.f : random.range(0.3f, 1.f), getFade(index));
							break;
						default:
							party.remove(index);
							std::swap(fadeEnds[index], fadeEnds.back());
							fadeEnds.pop_back();
							for (size_t bone = 0; bone < 2; ++bone)
							{
								glm::dvec3& last = before[before.size() - 2 + bone];
								before[index * 2 + bone] = last;
								last = NOT_SHOWN;
							}
							add();
						}
					}

					party.update(STEP);
					time += STEP;
					const Vector<glm::dvec3> after = party.getPositions();
					for (size_t i = 0; i < before.size(); ++i)
					{
						if (before[i] == NOT_SHOWN) continue;
						const size_t figure = i / 2;
						const bool fades = time < fadeEnds[figure] || party.figures[figure].animator->getLayerCount() > 1; //its clip can fade out at the end
						double limit = MAX_SPEED * Party::RUN.getSpeed() + (i % 2 == 1 ? 1.2 * Party::WAVE.getSpeed() : 0.0);
						if (fades) limit += 3.4 / MIN_FADE;
						const double distance = glm::length(after[i] - before[i]);
						if (!(distance < limit * STEP * 1.01 + 1e-5)) fail("seed %u, frame %d: figure %zu moved by %g instead of %g%s", seed, frame, figure, distance, limit * STEP, fades ? " while it fades" : "");
					}
					before = after;

					maxPoseCount = glm::max(maxPoseCount, party.countPoses());
					if (party.countPoses() < party.figures.size()) ++sharedFrames;
					if (party.world.system->getStats().poseCount != party.countPoses()) fail("frame %d: %zu poses are used, not %zu", frame, party.world.system->getStats().poseCount, party.countPoses());
				}
			}
			if (sharedFrames < 5000 || maxPoseCount < 40) fail("up to %zu poses, some were shared in %zu frames", maxPoseCount, sharedFrames);
		}

		//what everyone shows only depends on the time, not on the times before
		void testGroupClock()
		{
			constexpr double START = 5.0;
			Party party(8);
			Random random(23);
			auto playLoops = [&](size_t begin, size_t end, AnimationClip* clip, float fadeDuration)
			{
				for (size_t i = begin; i < end; ++i) party.figures[i].animator->play(clip, makeSettings(true, random.range(0.97f, 1.03f), random.range(0.f, 1.f), fadeDuration));
			};
			for (int i = 0; i < 60; ++i) party.add(nullptr, PlaySettings(), i < 50 ? party.group.get() : nullptr);
			playLoops(0, 60, party.walk, 0.f);
			for (size_t i = 0; i < 4; ++i)
			{
				Animator* animator = party.figures[i].animator.get();
				animator->play(party.wave, PlaySettings(), animator->addLayer(LayerMode::OVERRIDE, nullptr, 1.f));
			}
			for (double time = 0.0; time < START; time += 0.05) party.evaluate(time);
			party.evaluate(START);
			const Vector<glm::dvec3> atStart = party.getPositions();

			//one after the other: layers end, clips change with fades and without, join the group on the way to a bucket
			for (size_t i = 0; i < 2; ++i) party.figures[i].animator->stopLayer(1, 0.3f);
			for (size_t i = 2; i < 4; ++i) party.figures[i].animator->play(party.wave, makeSettings(false, 1.f, 0.2f, 0.2f), 1);
			playLoops(10, 14, party.run, 0.3f);
			for (size_t i = 14; i < 24; ++i) party.figures[i].animator->play(party.run, makeSettings(false, 1.f, 0.1f * float(i % 3), i % 2 == 0 ? 0.25f : 0.f));
			for (size_t i = 50; i < 53; ++i) party.figures[i].animator->setSkinningGroup(party.group);

			Vector<double> offsets = { 0.0 };
			for (double offset = 0.0; offset < 1.5; offset += 0.011) offsets.push_back(offset);
			Vector<Vector<glm::dvec3>> expected;
			for (double offset : offsets)
			{
				party.evaluate(START + offset);
				expected.push_back(party.getPositions());
			}
			check(party.countPoses() < 40, "hardly anyone shares");
			std::shuffle(offsets.begin(), offsets.end(), std::mt19937(5));
			for (double offset : offsets)
			{
				party.evaluate(START + offset);
				const size_t index = offset == 0.0 ? 0 : size_t(glm::round(offset / 0.011)) + 1;
				const double distance = getMaxDistance(expected[index], party.getPositions());
				if (!(distance < 1e-6)) fail("%g s after the changes: off by %g when it is not in order", offset, distance);
			}

			//also not on whether there was an update between the calls and the next time
			Vector<glm::dvec3> positions[2];
			for (bool hasUpdate : { true, false })
			{
				Party other(8);
				Random otherRandom(28);
				for (int i = 0; i < 30; ++i) other.add(other.walk, makeSettings(true, otherRandom.range(0.97f, 1.03f), otherRandom.range(0.f, 1.f)), nullptr);
				other.evaluate(START);
				for (size_t i = 0; i < 12; ++i) other.figures[i].animator->setSkinningGroup(other.group);
				for (size_t i = 12; i < 24; ++i) other.figures[i].animator->play(other.run, makeSettings(true, otherRandom.range(0.97f, 1.03f), otherRandom.range(0.f, 0.8f), 0.4f));
				if (hasUpdate) other.evaluate(START);
				other.evaluate(START + 0.2);
				positions[hasUpdate] = other.getPositions();
			}
			check(getMaxDistance(positions[0], positions[1]) == 0.0, "an update between the calls and the next time changes something");

			//the clock never jumped for those without a new clip
			party.evaluate(START);
			Vector<glm::dvec3> again = party.getPositions();
			for (size_t i = 0; i < again.size(); ++i)
			{
				const size_t figure = i / 2;
				const bool isCut = figure >= 14 && figure < 24;
				if (!isCut && !(glm::length(again[i] - atStart[i]) < 1e-5)) fail("figure %zu is off by %g at the time of the changes", figure, glm::length(again[i] - atStart[i]));
			}
			check(party.update(0.f) == 0, "poses are evaluated again while stopped");
		}

		void testGroupFades()
		{
			constexpr size_t LIMIT = 8;
			constexpr size_t COUNT = 80;
			for (bool hasEqualFades : { true, false })
			{
				Party party(LIMIT);
				Random random(24);
				for (size_t i = 0; i < COUNT; ++i) party.add(party.walk, makeSettings(true, 1.f, float(i) / COUNT), party.group);
				party.update(0.1f);
				check(party.countPoses() == LIMIT, "wrong number of poses before the fades");

				for (size_t i = 0; i < COUNT; ++i) party.figures[i].animator->play(party.run, makeSettings(true, 1.f, hasEqualFades ? 0.f : random.range(0.f, 0.8f), 0.3f));
				size_t maxPoseCount = 0;
				for (int frame = 0; frame < 30; ++frame)
				{
					party.update(1.f / 60.f);
					maxPoseCount = glm::max(maxPoseCount, party.countPoses());
				}
				//every bucket fades to the same one, or some of them to all others and the rest without a fade
				const size_t expected = hasEqualFades ? LIMIT : 2 * LIMIT;
				if (maxPoseCount != expected) fail("%zu poses during %s fades", maxPoseCount, hasEqualFades ? "equal" : "different");
				check(party.countPoses() == (hasEqualFades ? 1 : LIMIT), "wrong number of poses after the fades");
				checkCircle(party, Party::RUN, "after the fades");
			}

			//more members on their way to a bucket than there are extra poses
			Party party(LIMIT);
			for (size_t i = 0; i < COUNT; ++i) party.add(party.walk, makeSettings(true, 1.f, float(i) / COUNT), nullptr);
			party.update(0.f);
			check(party.countPoses() == COUNT, "figures without a group share");
			for (Party::Figure& figure : party.figures) figure.animator->setSkinningGroup(party.group);
			party.update(0.01f);
			check(party.countPoses() == 2 * LIMIT, "wrong number of poses on the way to the buckets");
			for (int i = 0; i < 60; ++i) party.update(1.f / 60.f);
			check(party.countPoses() == LIMIT, "not everyone has reached its bucket");
		}

		//clips that don't loop: they wait for the next bucket, and all show the same last pose
		void testGroupEnds()
		{
			constexpr size_t LIMIT = 8;
			for (float speed : { 1.f, -1.f })
			{
				Party party(LIMIT);
				Random random(25);
				for (int i = 0; i < 40; ++i) party.add(party.walk, makeSettings(true, 1.f, random.range(0.f, 1.f)), party.group);
				party.update(0.1f);

				Vector<glm::dvec3> before = party.getPositions();
				Vector<double> startTimes(party.figures.size(), 0.0);
				double time = 0.0;
				size_t maxPoseCount = 0;
				//all of them within one loop, without a fade
				for (int frame = 0; frame < 480; ++frame)
				{
					if (frame % 6 == 0 && frame / 6 < 40)
					{
						party.figures[frame / 6].animator->play(party.run, makeSettings(false, speed, speed < 0.f ? 0.8f : 0.f));
						startTimes[frame / 6] = time;
					}
					party.update(1.f / 240.f);
					time += 1.0 / 240.0;
					maxPoseCount = glm::max(maxPoseCount, party.countPoses());
					for (size_t i = 0; i < party.figures.size(); ++i)
					{
						if (startTimes[i] == 0.0 && (i > 0 || frame == 0)) continue;
						const double played = speed < 0.f ? 0.8 - party.figures[i].animator->getTime() : party.figures[i].animator->getTime();
						const double wait = glm::min(time - startTimes[i], 0.8) - played;
						//the first ones began on their own and joined the nearest bucket later
						const double minWait = i <= LIMIT ? -0.4 / LIMIT : 0.0;
						if (!(wait > minWait - 1e-6 && wait < 0.8 / LIMIT + 1e-6)) fail("speed %g: figure %zu waits for %g s", speed, i, wait);
					}
				}
				//the buckets of both clips and the last pose, and while the second one doesn't share yet
				if (maxPoseCount > 3 * LIMIT + 1) fail("speed %g: %zu poses", speed, maxPoseCount);
				check(party.countPoses() == 1, "more than one last pose");
				check(party.update(0.01f) == 0, "the last pose is evaluated again");
				checkCircle(party, Party::RUN, "last pose");

				//the clip before goes on while a figure waits
				Animator* animator = party.add(party.walk, makeSettings(true), party.group);
				party.update(0.001f);
				animator->play(party.run, makeSettings(false, speed, speed < 0.f ? 0.8f : 0.f));
				size_t waitingFrames = 0;
				for (int frame = 0; frame < 120; ++frame)
				{
					party.update(0.001f);
					const double walked = 0.002 + 0.001 * frame;
					if (glm::length(party.getPosition(40) - Party::WALK.getPosition(walked)) < Party::TOLERANCE) ++waitingFrames;
				}
				if (waitingFrames < 5 || waitingFrames > 101) fail("speed %g: the clip before goes on for %zu ms", speed, waitingFrames);
			}
		}

		//those that have ended need no way to the bucket
		void testGroupEndedMembers()
		{
			for (int i = 0; i < 10; ++i)
			{
				Party party(8);
				for (int k = 0; k < 8; ++k) party.add(party.walk, makeSettings(false, 1.f, 0.1f * float(k)), party.group);
				party.update(0.f);
				party.evaluate(3.0 + 0.013 * i);
				check(party.countPoses() == 8, "figures share below the limit");
				party.add(party.walk, makeSettings(false, 1.f, 0.f), party.group);
				party.evaluate(3.0 + 0.013 * i);
				if (party.countPoses() != 2) fail("%zu poses, not only the last one and the one of the new figure", party.countPoses());
			}
		}

		void testGroupRootMotion()
		{
			constexpr size_t COUNT = 40;
			constexpr double HALF_BUCKET = 0.5 / 8.0;
			Party party(8);
			Random random(26);
			RootMotionSettings settings;
			settings.mode = RootMotionMode::EXTRACT;
			for (size_t i = 0; i < COUNT; ++i)
			{
				party.add(party.stride, makeSettings(true, i % 2 == 0 ? 1.f : 1.04f, random.range(0.f, 1.f)), nullptr);
				party.figures.back().animator->setRootMotion(settings);
			}
			party.evaluate(2.0);
			for (Party::Figure& figure : party.figures) figure.movement = IDENTITY;
			Vector<double> times;
			for (Party::Figure& figure : party.figures) times.push_back(figure.animator->getTime());
			auto getDistance = [&](size_t i) { return party.figures[i].movement.m[2][3] / Party::STRIDE; };
			auto checkDistances = [&](double seconds, double tolerance, const char* what)
			{
				for (size_t i = 0; i < COUNT; ++i)
				{
					if (!(glm::abs(getDistance(i) - seconds) < tolerance)) fail("%s: figure %zu moved for %g s instead of %g", what, i, getDistance(i), seconds);
					//the movement and the pose are at the same time
					const double difference = getLoopDifference(times[i] + getDistance(i), party.figures[i].animator->getTime(), 1.0);
					if (!(difference < 1e-5)) fail("%s: figure %zu is at another time than its movement, off by %g", what, i, difference);
				}
			};

			//in three steps, so that some join the group in the middle of a loop
			for (Party::Figure& figure : party.figures) figure.animator->setSkinningGroup(party.group);
			party.evaluate(2.0);
			check(party.countPoses() <= 16, "too many poses");
			for (size_t i = 0; i < COUNT; ++i) times[i] = party.figures[i].animator->getTime() - getDistance(i);
			for (double time : { 2.05, 2.4, 7.3 })
			{
				party.evaluate(time);
				checkDistances(time - 2.0, HALF_BUCKET + 1e-5, "forward");
			}
			check(party.countPoses() <= 8, "root motion prevents sharing");
			for (double time : { 3.6, 2.2, 2.0 })
			{
				party.evaluate(time);
				checkDistances(time - 2.0, HALF_BUCKET + 1e-5, "backward");
			}
			for (size_t i = 0; i < COUNT; ++i)
			{
				if (!(glm::abs(getDistance(i)) < 1e-5)) fail("figure %zu is off by %g after going back", i, getDistance(i));
			}

			//a new root motion mode also changes what fades out
			settings.mode = RootMotionMode::KEEP;
			party.evaluate(2.7);
			for (size_t i = 0; i < 4; ++i) party.figures[i].animator->setRootMotion(settings);
			for (Party::Figure& figure : party.figures) figure.animator->play(party.walk, makeSettings(true, 1.f, 0.f, 0.3f));
			party.evaluate(2.7);
			for (size_t i = 0; i < COUNT; ++i)
			{
				const double z = party.getPosition(i).z;
				if ((z > 0.0) != (i < 4)) fail("figure %zu is at %g when the fade begins", i, z);
			}

			//two kinds begin to share, which is one more than the group has extra poses for. An update before that changes nothing
			double distances[2][2];
			for (bool hasUpdate : { true, false })
			{
				settings.mode = RootMotionMode::EXTRACT;
				Party small(1);
				auto add = [&](float speed, float startTime)
				{
					small.add(small.stride, makeSettings(true, speed, startTime), small.group)->setRootMotion(settings);
				};
				add(1.04f, 0.3f);
				add(1.6f, 0.7f);
				small.evaluate(2.0);
				for (Party::Figure& figure : small.figures) figure.movement = IDENTITY;
				small.world.system->setTime(3.0);
				if (hasUpdate) small.update(0.f);
				add(1.04f, 0.f);
				add(1.6f, 0.f);
				small.evaluate(5.0);
				for (size_t i = 0; i < 2; ++i) distances[hasUpdate][i] = small.figures[i].movement.m[2][3];
			}
			for (size_t i = 0; i < 2; ++i)
			{
				if (!(glm::abs(distances[0][i] - distances[1][i]) < 1e-5)) fail("figure %zu moved for %g, without an update before the change %g", i, distances[1][i], distances[0][i]);
			}
		}

		void testSharingDisabled()
		{
			constexpr size_t COUNT = 50;
			Party shared(8);
			Party unique(8);
			unique.world.system->setSharingEnabled(false);
			for (Party* party : { &shared, &unique })
			{
				Random random(27);
				for (size_t i = 0; i < COUNT; ++i) party->add(party->walk, makeSettings(true, random.range(0.8f, 1.2f), random.range(0.f, 1.f)), party->group);
				party->update(0.1f);
				for (size_t i = 0; i < COUNT; i += 2) party->figures[i].animator->play(party->run, makeSettings(true, 1.f, random.range(0.f, 0.8f), 0.2f));
			}
			for (int frame = 0; frame < 60; ++frame)
			{
				shared.update(0.017f);
				unique.update(0.017f);
				check(unique.countPoses() == COUNT && shared.countPoses() < COUNT, "wrong number of poses");
				const double distance = getMaxDistance(shared.getPositions(), unique.getPositions());
				if (distance != 0.0) fail("frame %d: off by %g without sharing", frame, distance);
			}
			unique.world.system->setSharingEnabled(true);
			unique.world.system->setPlaying(false);
			unique.update(0.f);
			check(unique.countPoses() == shared.countPoses(), "sharing doesn't start when it is enabled");
			check(getMaxDistance(shared.getPositions(), unique.getPositions()) == 0.0, "a pose changed when sharing was enabled");

			//with the ids that were freed, for the same poses or others
			unique.update(0.f);
			unique.world.system->setSharingEnabled(false);
			unique.update(0.f);
			size_t shownCount = 0;
			for (size_t i = 0; i < COUNT; ++i) shownCount += unique.isShown(i);
			check(unique.countPoses() == COUNT && shownCount == COUNT, "a pose with a used id was not evaluated");
			check(shownCount == COUNT && getMaxDistance(shared.getPositions(), unique.getPositions()) == 0.0, "a pose changed when sharing was disabled");
		}

		void testGroupRetargeting()
		{
			Party party(6);
			RCObjectPtr<Skeleton> other = makeSkeleton({ INVALID_BONE, 0 }, { makeTransform(vec3p(0.f, 2.f, 0.f)), makeTransform(vec3p(0.f, 1.f, 0.f)) }, "rig|Bone_");
			Vector<float> times, rotations;
			for (int i = 0; i <= 60; ++i)
			{
				times.push_back(float(i) / 60.f);
				append(rotations, rotateZ(6.f * float(i)));
			}
			ClipBuilder builder;
			builder.add(0, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, rotations);
			RCObjectPtr<AnimationClip> clip = builder.create(other, 1.f);
			for (int i = 0; i < 30; ++i) party.add(clip, makeSettings(true, 1.f, float(i) / 30.f), party.group);
			party.update(0.1f);
			party.world.system->setPlaying(false);
			auto getMatrices = [&]()
			{
				Vector<mat3x4p> matrices;
				for (const Party::Figure& figure : party.figures) matrices.append(party.poses[figure.pose].begin(), party.poses[figure.pose].end());
				return matrices;
			};
			const Vector<mat3x4p> before = getMatrices();
			check(party.countPoses() == 6, "wrong number of poses");

			RetargetSettings settings;
			settings.turn = glm::radians(90.f);
			settings.findTurn = false;
			check(party.world.system->setRetargetSettings(other, party.skeleton, settings), "the settings were refused");
			party.update(0.f);
			check(party.countPoses() == 6, "wrong number of poses with new settings");
			const Vector<mat3x4p> turned = getMatrices();
			check(!areIdentical(before, turned), "new settings change nothing");
			party.world.system->setSharingEnabled(false);
			party.update(0.f);
			check(party.countPoses() == 30 && areIdentical(turned, getMatrices()), "shared poses have the old settings");

			//new members are of the same kind as the ones before
			party.world.system->setSharingEnabled(true);
			party.add(clip, makeSettings(true, 1.f, 0.4f), party.group);
			party.update(0.f);
			check(party.countPoses() == 6, "a new member doesn't share with those that got new settings");
		}

		void testUpdateRates()
		{
			constexpr size_t COUNT = 64;
			constexpr float RATE = 15.f;
			constexpr int STEPS_PER_INTERVAL = 4;
			Party party(0);
			RCObjectPtr<SkinningGroup> group = party.createGroupWithRates(RATE, 0.f);
			Random random(40);
			for (size_t i = 0; i < COUNT; ++i) party.add(party.walk, makeSettings(true, 1.f, random.range(0.f, 1.f)), group);
			check(party.update(0.f) == COUNT, "new poses have to wait");

			Vector<int> counts(COUNT, 0);
			Vector<int> lastSteps(COUNT, -1);
			auto evaluateSteps = [&](int stepCount, bool isRegular)
			{
				double seconds = 0.0;
				for (int step = 0; step < stepCount; ++step)
				{
					const float duration = isRegular ? 1.f / 60.f : random.range(0.002f, 0.03f);
					seconds += duration;
					const size_t count = party.update(duration);
					if (isRegular && !(count >= COUNT / STEPS_PER_INTERVAL - 3 && count <= COUNT / STEPS_PER_INTERVAL + 3)) fail("step %d: %zu poses are not evenly spread", step, count);
					for (size_t i = 0; i < COUNT; ++i)
					{
						if (!party.isEvaluated(i)) continue;
						++counts[i];
						const int interval = step - lastSteps[i];
						if (isRegular && lastSteps[i] >= 0 && glm::abs(interval - STEPS_PER_INTERVAL) > 1) fail("step %d: figure %zu had to wait for %d steps", step, i, interval);
						lastSteps[i] = step;
						const double distance = glm::length(party.getPosition(i) - Party::WALK.getPosition(party.figures[i].animator->getTime()));
						if (!(distance < Party::TOLERANCE)) fail("step %d: figure %zu is not at the time of the clock, off by %g", step, i, distance);
					}
				}
				return seconds;
			};
			double seconds = evaluateSteps(240, true);
			//the rate is in seconds, not in updates
			seconds += evaluateSteps(400, false);
			for (size_t i = 0; i < COUNT; ++i)
			{
				if (!(glm::abs(counts[i] - seconds * RATE) <= 1.01)) fail("figure %zu was evaluated %d times in %g s", i, counts[i], seconds);
			}
		}

		void testScreenSizes()
		{
			constexpr double SECONDS = 4.0;
			constexpr float STEP = 1.f / 240.f;
			constexpr double EVERY = 1.0 / STEP;
			Party party(0);
			struct Case
			{
				float updateRate;
				float minUpdateRate;
				float size;
				double rate;
				double halfRate; //with half of the scale
			};
			const Vector<Case> cases = { { 0.f, 10.f, 0.f, 10.0, 5.0 }, { 0.f, 10.f, 0.05f, 20.0, 10.0 }, { 0.f, 10.f, 0.125f, 35.0, 17.5 }, { 0.f, 10.f, 0.25f, EVERY, 30.0 },
				{ 0.f, 10.f, 3.f, EVERY, 30.0 }, { 0.f, 0.f, 0.f, EVERY, 30.0 }, { 20.f, 0.f, 0.f, 20.0, 10.0 }, { 20.f, 10.f, 0.125f, 15.0, 7.5 }, { 20.f, 10.f, 1.f, 20.0, 10.0 },
				{ 20.f, 50.f, 0.f, 20.0, 10.0 } };
			for (const Case& expected : cases)
			{
				RCObjectPtr<SkinningGroup> group = party.createGroupWithRates(expected.updateRate, expected.minUpdateRate);
				party.add(party.walk, makeSettings(true, 1.f), group)->setScreenSize(expected.size);
			}
			party.add(party.walk, makeSettings(true, 1.f), nullptr)->setScreenSize(0.f);
			auto count = [&]()
			{
				party.update(STEP);
				Vector<int> counts(party.figures.size(), 0);
				for (int step = 0; step < int(SECONDS * EVERY); ++step)
				{
					party.update(STEP);
					for (size_t i = 0; i < counts.size(); ++i) counts[i] += party.isEvaluated(i);
				}
				return counts;
			};
			for (float scale : { 1.f, 0.5f })
			{
				party.world.system->setUpdateRateScale(scale);
				const Vector<int> counts = count();
				for (size_t i = 0; i < cases.size(); ++i)
				{
					const double expected = scale == 1.f ? cases[i].rate : cases[i].halfRate;
					if (!(glm::abs(counts[i] - expected * SECONDS) <= 1.01)) fail("size %g with rates of %g and %g, scaled by %g: %d poses in %g s, not %g per second",
						cases[i].size, cases[i].updateRate, cases[i].minUpdateRate, scale, counts[i], SECONDS, expected);
				}
				check(counts[cases.size()] == int(SECONDS * EVERY), "a figure without a group has to wait");
			}

			//a shared pose has the size of its largest member
			party.world.system->setUpdateRateScale(1.f);
			party.figures.clear();
			SkinningGroupSettings settings;
			settings.maxUniquePoses = 2;
			settings.minUpdateRate = 10.f;
			RCObjectPtr<SkinningGroup> group = own(party.world.system->createSkinningGroup(settings));
			for (int i = 0; i < 10; ++i) party.add(party.walk, makeSettings(true, 1.f, i % 2 == 0 ? 0.f : 0.5f), group)->setScreenSize(i == 6 ? 0.25f : 0.01f);
			const Vector<int> counts = count();
			check(party.countPoses() == 2 && counts[0] == int(SECONDS * EVERY), "a shared pose doesn't have the rate of its largest member");
			check(counts[1] < 14 * SECONDS, "the size of one shared pose changes another one");
			party.figures[6].animator->setScreenSize(0.01f);
			check(count()[0] < 14 * SECONDS, "a shared pose keeps the rate of a member that has become smaller");
		}

		//when the clock is stopped or set, poses that aren't due reach it too
		void testHeldPosesReachClock()
		{
			Party held(8);
			Party exact(8);
			SkinningGroupSettings settings;
			settings.maxUniquePoses = 8;
			settings.updateRate = 5.f;
			held.group = own(held.world.system->createSkinningGroup(settings));
			held.world.system->setMaxVerticesPerUpdate(1);
			auto change = [&](const std::function<void(Party&)>& function)
			{
				for (Party* party : { &held, &exact }) function(*party);
			};
			change([](Party& party)
			{
				Random random(41);
				for (int i = 0; i < 6; ++i) party.add(party.run, makeSettings(true, 1.f, random.range(0.f, 0.8f)), party.group);
				for (int i = 0; i < 20; ++i) party.add(party.walk, makeSettings(true, 1.f, random.range(0.f, 1.f)), party.group);
				party.update(0.1f);
			});
			auto play = [&](int seed)
			{
				double distance = 0.0;
				for (int frame = 0; frame < 40; ++frame)
				{
					if (frame == 30) change([&](Party& party) { party.figures[seed].animator->play(party.run, makeSettings(true, 1.f, 0.f, 0.4f)); });
					change([](Party& party) { party.update(0.017f); });
					distance = glm::max(distance, getMaxDistance(held.getPositions(), exact.getPositions()));
				}
				check(distance > 0.05, "poses are not held");
			};
			auto expectEqual = [&](const char* what)
			{
				change([](Party& party) { party.update(0.f); });
				const double distance = getMaxDistance(held.getPositions(), exact.getPositions());
				if (distance != 0.0) fail("%s: off by %g", what, distance);
			};
			play(10);
			change([](Party& party) { party.world.system->setPlaying(false); });
			expectEqual("stopped");
			check(held.update(0.017f) == 0, "poses are evaluated again while the clock is stopped");
			change([](Party& party) { party.world.system->setTime(3.21); });
			expectEqual("set while it is stopped");

			change([](Party& party) { party.world.system->setPlaying(true); });
			play(11);
			change([](Party& party) { party.world.system->setTime(7.77); });
			expectEqual("set while it plays");
			play(12);
			change([](Party& party) { party.world.system->step(0.05); });
			expectEqual("a step while it plays");
			held.update(0.017f);
			check(held.evaluated.size() < held.countPoses(), "poses are not held anymore after the clock was set");
		}

		void testVertexLimit()
		{
			constexpr size_t VERTEX_COUNT = 100;
			constexpr int STEP_COUNT = 400;
			constexpr float STEP = 1.f / 60.f;
			const Vector<vec3p> positions(VERTEX_COUNT, vec3p(0.f));
			const Vector<SkinnedVertex> weights(VERTEX_COUNT, { { 0, 0, 0, 0 }, { 65535, 0, 0, 0 } });
			auto createParty = [&](RCObjectPtr<SkinningGroup>& group)
			{
				std::unique_ptr<Party> party = std::make_unique<Party>(0);
				party->skin->addGeometry(positions.data(), weights[0].joints, 4, VERTEX_COUNT);
				group = party->createGroupWithRates(0.f, 0.f);
				return party;
			};

			struct Kind
			{
				size_t count;
				float size;
				double interval; //in updates, when the waiting time is inversely proportional to the size
			};
			const Kind kinds[] = { { 10, 1.f, 1.91 }, { 90, 0.1f, 19.1 }, { 5, 0.f, 95.5 } };
			RCObjectPtr<SkinningGroup> group;
			std::unique_ptr<Party> party = createParty(group);
			party->world.system->setMaxVerticesPerUpdate(10 * VERTEX_COUNT);
			Vector<double> intervals;
			for (const Kind& kind : kinds)
			{
				for (size_t i = 0; i < kind.count; ++i)
				{
					party->add(party->walk, makeSettings(true, 1.f), group)->setScreenSize(kind.size);
					intervals.push_back(kind.interval);
				}
			}
			const size_t figureCount = party->figures.size();
			check(party->update(STEP) == figureCount, "new poses have to wait for the limit");
			Vector<int> counts(figureCount, 0);
			Vector<int> lastSteps(figureCount, 0);
			for (int step = 1; step <= STEP_COUNT; ++step)
			{
				const size_t count = party->update(STEP);
				const AnimationStats stats = party->world.system->getStats();
				if (count != 10 || stats.evaluatedVertexCount != count * VERTEX_COUNT || stats.waitingPoseCount != figureCount - count)
				{
					fail("step %d: %zu poses, %zu vertices and %zu waiting", step, count, stats.evaluatedVertexCount, stats.waitingPoseCount);
				}
				for (size_t i = 0; i < figureCount; ++i)
				{
					if (party->isEvaluated(i))
					{
						++counts[i];
						lastSteps[i] = step;
					}
					else if (step - lastSteps[i] > intervals[i] * 1.5 + 2)
					{
						fail("step %d: figure %zu has been waiting for %d steps", step, i, step - lastSteps[i]);
						lastSteps[i] = step;
					}
				}
			}
			for (size_t i = 0; i < figureCount; ++i)
			{
				if (!(glm::abs(counts[i] - STEP_COUNT / intervals[i]) <= 1 + 0.15 * STEP_COUNT / intervals[i])) fail("figure %zu was evaluated %d times, not %g", i, counts[i], STEP_COUNT / intervals[i]);
			}

			//figures without a group count towards the limit
			party = createParty(group);
			party->world.system->setMaxVerticesPerUpdate(10 * VERTEX_COUNT);
			for (int i = 0; i < 26; ++i) party->add(party->walk, makeSettings(true, 1.f), i < 6 ? nullptr : group);
			party->update(STEP);
			for (int step = 0; step < 10; ++step)
			{
				if (party->update(STEP) != 10) fail("step %d: %zu poses, not 6 without a group and 4 more", step, party->evaluated.size());
			}

			//less than one pose. Figures without a group take everything, and still one of the others gets a turn, also when the clips run backwards
			party = createParty(group);
			party->world.system->setTimeScale(-1.0);
			party->world.system->setMaxVerticesPerUpdate(VERTEX_COUNT / 2);
			for (int i = 0; i < 20; ++i) party->add(party->walk, makeSettings(true, 1.f), nullptr);
			for (int i = 0; i < 7; ++i) party->add(party->walk, makeSettings(true, 1.f), group);
			party->update(STEP);
			Vector<int> turns(7, 0);
			for (int step = 0; step < 70; ++step)
			{
				if (party->update(STEP) != 21) fail("step %d: %zu poses, not 20 without a group and one more", step, party->evaluated.size());
				for (size_t i = 0; i < 7; ++i) turns[i] += party->isEvaluated(20 + i);
			}
			check(std::all_of(turns.begin(), turns.end(), [](int count) { return count == 10; }), "poses don't take turns");

			//poses that stay the same take no turns
			party = createParty(group);
			party->world.system->setMaxVerticesPerUpdate(VERTEX_COUNT / 2);
			for (int i = 0; i < 20; ++i) party->add(party->walk, makeSettings(false, 1.f, 1.f), group);
			party->add(party->walk, makeSettings(true, 1.f), group);
			party->update(STEP);
			for (int step = 0; step < 30; ++step)
			{
				if (party->update(STEP) != 1 || !party->isEvaluated(20)) fail("step %d: a pose has to wait for others that don't change", step);
			}
		}

		//a shared pose is older than the one that a figure had before
		void testJoinsWithRates()
		{
			constexpr size_t FIRST_MEMBERS = 16;
			constexpr size_t COUNT = 76;
			constexpr size_t FRAMES_PER_MEMBER = 6; //so that there are poses for all that are on their way to a bucket
			Party party(8);
			SkinningGroupSettings settings;
			settings.maxUniquePoses = 8;
			settings.updateRate = 6.f;
			RCObjectPtr<SkinningGroup> group = own(party.world.system->createSkinningGroup(settings));
			Random random(42);
			for (size_t i = 0; i < COUNT; ++i) party.add(party.stride, makeSettings(true, 1.f, random.range(0.f, 1.f)), i < FIRST_MEMBERS ? group.get() : nullptr);
			party.update(0.017f);
			Vector<double> times;
			for (size_t i = 0; i < COUNT; ++i) times.push_back(party.getPosition(i).z / Party::STRIDE);
			for (size_t frame = 0; frame < COUNT * FRAMES_PER_MEMBER + 60; ++frame)
			{
				if (frame % FRAMES_PER_MEMBER == 0 && frame < COUNT * FRAMES_PER_MEMBER) party.figures[frame / FRAMES_PER_MEMBER].animator->setSkinningGroup(group);
				party.update(0.017f);
				for (size_t i = 0; i < COUNT; ++i)
				{
					const double time = party.getPosition(i).z / Party::STRIDE;
					const double step = time - times[i] - glm::round(time - times[i]);
					if (!(step > -1e-5)) fail("frame %zu: figure %zu goes back by %g s", frame, i, -step);
					times[i] = time;
				}
			}
			check(party.countPoses() <= 8, "figures don't share");
		}

		void testPoseIds()
		{
			Mover mover;
			AnimationUpdateResult result = mover.world.update(0.f);
			check(result.changedAnimatorCount == 1 && result.changedAnimators[0].animator == mover.animator.get() && result.changedAnimators[0].pose == result.poses[0].pose,
				"a new animator is not listed with its pose");
			uint32_t first = result.poses[0].pose;

			RCObjectPtr<Animator> second = mover.world.createAnimator(mover.skeleton, mover.skin);
			RCObjectPtr<Animator> neverUpdated = mover.world.createAnimator(mover.skeleton, mover.skin);
			neverUpdated = RCObjectPtr<Animator>();
			result = mover.world.update(0.f);
			check(result.changedAnimatorCount == 1 && result.changedAnimators[0].animator == second.get() && result.changedAnimators[0].pose != first, "the second animator has no pose of its own");
			check(result.unusedPoseCount == 0, "a pose is unused");
			uint32_t secondPose = result.changedAnimators[0].pose;

			second = RCObjectPtr<Animator>();
			RCObjectPtr<Animator> third = mover.world.createAnimator(mover.skeleton, mover.skin);
			result = mover.world.update(0.f);
			check(result.unusedPoseCount == 1 && result.unusedPoses[0] == secondPose, "the pose of a released animator is not unused");
			check(result.changedAnimatorCount == 1 && result.changedAnimators[0].pose != secondPose && result.changedAnimators[0].pose != first, "a pose is used again too early");

			RCObjectPtr<Animator> fourth = mover.world.createAnimator(mover.skeleton, mover.skin);
			result = mover.world.update(0.f);
			check(result.unusedPoseCount == 0 && result.changedAnimatorCount == 1 && result.changedAnimators[0].pose == secondPose, "a free pose is not used again");

			//several skins: one update each, in order
			RCObjectPtr<Skin> secondSkin = makeSkin(mover.skeleton);
			Skin* skins[] = { mover.skin.get(), secondSkin.get() };
			RCObjectPtr<Animator> twoSkins = own(mover.world.system->createAnimator(mover.skeleton, skins, 2));
			result = mover.world.update(0.f);
			check(result.poseCount == 2 && result.poses[0].pose == result.poses[1].pose && result.poses[0].skinIndex == 0 && result.poses[1].skinIndex == 1, "wrong updates for two skins");
		}

		void testInvalidDefinitions()
		{
			BoneTransform rest = makeTransform(vec3p(1.f));
			BoneDefinition wrongOrder[] = { { "a", 1, rest }, { "b", INVALID_BONE, rest } };
			check(own(createSkeleton("wrong order", wrongOrder, 2)).get() == nullptr, "a parent after its child was accepted");
			check(own(createSkeleton("empty", nullptr, 0)).get() == nullptr, "a skeleton without bones was accepted");

			Mover mover;
			uint32_t missingBone = 1;
			check(own(createSkin(mover.skeleton, &missingBone, nullptr, 1)).get() == nullptr, "a joint without a bone was accepted");

			ClipBuilder descending;
			descending.add(0, ChannelPath::SCALE, ChannelInterpolation::LINEAR, { 1.f, 0.f }, { 1, 1, 1, 1, 1, 1 });
			check(descending.create(mover.skeleton, 1.f).get() == nullptr, "descending times were accepted");
			ClipBuilder wrongBone;
			wrongBone.add(1, ChannelPath::SCALE, ChannelInterpolation::LINEAR, { 0.f }, { 1, 1, 1 });
			check(wrongBone.create(mover.skeleton, 1.f).get() == nullptr, "a channel without a bone was accepted");
			ClipBuilder noKeys;
			noKeys.add(0, ChannelPath::SCALE, ChannelInterpolation::LINEAR, {}, {});
			check(noKeys.create(mover.skeleton, 1.f).get() == nullptr, "a channel without keys was accepted");

			//clips of a skeleton without a common bone are refused and the old clip goes on
			RCObjectPtr<Skeleton> equal = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) });
			RCObjectPtr<Skeleton> otherName = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) }, "other");
			RCObjectPtr<Skeleton> otherRest = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f, 0.1f, 0.f)) });
			RCObjectPtr<AnimationClip> equalClip = ClipBuilder().create(equal, 1.f);
			mover.animator->play(equalClip, PlaySettings());
			check(!mover.animator->play(ClipBuilder().create(otherName, 1.f), PlaySettings()) && mover.animator->getClip() == equalClip.get(), "the clip of a skeleton with other bones was accepted");
			check(mover.animator->play(ClipBuilder().create(otherRest, 1.f), PlaySettings()), "the clip of a skeleton with another rest pose was refused");
			for (Skeleton* skeleton : { otherName.get(), otherRest.get() })
			{
				Skin* skin = mover.skin.get();
				check(own(mover.world.system->createAnimator(skeleton, &skin, 1)).get() == nullptr, "the skin of another skeleton was accepted");
			}
		}

		//the bones in model space while a clip plays on a skeleton. prepare gets the system before that
		template<typename Prepare>
		Vector<mat3x4p> evaluateClip(Skeleton* skeleton, Skin* skin, AnimationClip* clip, double time, const Prepare& prepare)
		{
			World world;
			prepare(world.system.get());
			RCObjectPtr<Animator> animator = world.createAnimator(skeleton, skin);
			if (clip != nullptr && !animator->play(clip, makeSettings(false))) fail("a clip was refused");
			Vector<mat3x4p> matrices = world.evaluate(time);
			if (matrices.size() != skeleton->getBoneCount()) fail("%zu matrices", matrices.size());
			matrices.resize(skeleton->getBoneCount());
			return matrices;
		}

		Vector<mat3x4p> evaluateClip(const Humanoid& humanoid, AnimationClip* clip, double time)
		{
			return evaluateClip(humanoid.skeleton, humanoid.skin, clip, time, [](AnimationSystem*) {});
		}

		void testRetargetingToEqual()
		{
			//no humanoid, and rest scales that also mirror
			constexpr size_t BONE_COUNT = 24;
			Random random(31);
			Vector<uint32_t> parents;
			Vector<BoneTransform> rest;
			for (size_t i = 0; i < BONE_COUNT; ++i)
			{
				parents.push_back(i == 0 ? INVALID_BONE : uint32_t(i - 1 - random.index(glm::min(i, size_t(4)))));
				const vec3p mirroring(random.index(4) == 0 ? -1.f : 1.f, random.index(4) == 0 ? -1.f : 1.f, random.index(4) == 0 ? -1.f : 1.f);
				rest.push_back(makeTransform(random.vector(-1.f, 1.f), random.rotation(), mirroring * random.range(0.8f, 1.2f)));
			}
			RCObjectPtr<Skeleton> source = makeSkeleton(parents, rest, "rig:Part");
			RCObjectPtr<Skeleton> target = makeSkeleton(parents, rest, "part_");
			RCObjectPtr<Skin> sourceSkin = makeSkin(source);
			RCObjectPtr<Skin> targetSkin = makeSkin(target);

			//some bones have no keys
			ClipBuilder builder;
			for (uint32_t bone = 0; bone < BONE_COUNT; ++bone)
			{
				const Vector<float> rotationTimes = bone % 2 == 0 ? Vector<float>{ 0.f, 0.2f, 0.3f, 0.5f, 1.f } : Vector<float>{ 0.f, 0.6f, 1.f };
				Vector<float> rotations, translations;
				for (size_t i = 0; i < rotationTimes.size(); ++i)
				{
					append(rotations, random.rotation());
					append(translations, random.vector(-1.f, 1.f));
				}
				if (bone % 5 != 3) builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, rotationTimes, rotations);
				translations.resize(9);
				if (bone % 3 == 0) builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 0.6f, 1.f }, translations);
			}
			RCObjectPtr<AnimationClip> clip = builder.create(source, 1.f);

			Vector<const char*> movingBones;
			for (size_t i = 0; i < BONE_COUNT; ++i) movingBones.push_back(target->getBoneName(i));
			RetargetSettings settings;
			settings.movingBones = movingBones.data();
			settings.movingBoneCount = movingBones.size();
			for (double time : { 0.0, 0.31, 0.6, 0.99, 1.0 })
			{
				const Vector<mat3x4p> expected = evaluateClip(source, sourceSkin, clip, time, [](AnimationSystem*) {});
				const Vector<mat3x4p> actual = evaluateClip(target, targetSkin, clip, time, [&](AnimationSystem* system)
				{
					check(system->setRetargetSettings(source, target, settings), "the settings were refused");
					const RetargetReport report = system->getRetargetReport(source, target);
					check(report.matchCount == BONE_COUNT && report.matches[7].sourceBone == 7 && report.matches[7].type == BoneMatchType::SIMILAR_NAME, "wrong matches");
					check(report.turn == 0.f && glm::abs(report.movementScale - 1.f) < 1e-6f, "equal skeletons need a turn or a scale");
				});
				const double difference = getDifference(expected, actual);
				if (!(difference < 1e-5)) fail("difference %g at %.2f s", difference, time);
			}
		}

		void testBoneMatching()
		{
			for (const Naming& sourceNaming : NAMINGS)
			{
				const Humanoid source(sourceNaming, Shape());
				for (const Naming& targetNaming : NAMINGS)
				{
					if (&sourceNaming == &targetNaming) continue;
					Shape shape;
					shape.arm = 0.3; //so that they are never equal
					const Humanoid target(targetNaming, shape);
					World world;
					const RetargetReport report = world.system->getRetargetReport(source.skeleton, target.skeleton);
					size_t matchCount = 0;
					for (uint32_t i = 0; i < target.getBoneCount(); ++i)
					{
						std::string part = target.getPart(i);
						for (const char* chain : { "spine", "neck" })
						{
							if (part.compare(0, strlen(chain), chain) != 0) continue;
							const double count = double(target.getLength(chain));
							const double index = std::stod(part.substr(strlen(chain)));
							const double last = double(source.getLength(chain) - 1);
							part = chain + std::to_string(int(std::round(count > 1.0 ? index / (count - 1.0) * last : last)));
						}
						const uint32_t expected = part.compare(0, 5, "other") == 0 ? INVALID_BONE : source.find(part);
						matchCount += expected != INVALID_BONE;
						const BoneMatch& match = report.matches[i];
						if (match.sourceBone != expected || (match.type == BoneMatchType::NONE) != (expected == INVALID_BONE))
						{
							fail("%s to %s: %s got %s", sourceNaming.name, targetNaming.name, target.skeleton->getBoneName(i), match.sourceBone != INVALID_BONE ? source.skeleton->getBoneName(match.sourceBone) : "nothing");
						}
					}
					if (report.matchCount != matchCount) fail("%s to %s: %zu matches instead of %zu", sourceNaming.name, targetNaming.name, report.matchCount, matchCount);
				}
			}
		}

		void testRetargeting()
		{
			//made in an A-pose, looking to the side, with other axes, and in the units of another program
			Shape sourceShape;
			sourceShape.armAngle = 50.0;
			sourceShape.facing = 90.0;
			sourceShape.isPlaced = true;
			sourceShape.axesSeed = 5;
			sourceShape.root = glm::dvec3(0.3, 0.1, -0.2);
			sourceShape.skirtLength = 30;
			Shape shapes[3];
			shapes[0].axesSeed = 6;
			shapes[0].skirtLength = 30;
			shapes[0].arm = 0.25;
			shapes[1].upperLeg = 0.7;
			shapes[1].lowerLeg = 0.6;
			shapes[1].ankle = 0.12;
			shapes[1].arm = 0.2;
			shapes[1].facing = -60.0;
			shapes[1].isPlaced = true;
			shapes[1].axesSeed = 7;
			shapes[2].armAngle = 85.0;
			shapes[2].upperLeg = 0.3;

			for (const Naming* sourceNaming : { &UNREAL, &MIXAMO })
			{
				const Humanoid source(*sourceNaming, sourceShape);
				ClipBuilder rootBuilder;
				Vector<float> rootRotations;
				append(rootRotations, source.skeleton->getRestTransform(0).rotation);
				append(rootRotations, glm::angleAxis(1.f, glm::normalize(vec3p(0.5f, 1.f, -0.3f))) * source.skeleton->getRestTransform(0).rotation);
				rootBuilder.add(0, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f, 1.f }, rootRotations);
				const RCObjectPtr<AnimationClip> clips[] = { source.createClip(8, 1.f, 70.f, true), rootBuilder.create(source.skeleton, 1.f) };
				const Vector<mat3x4p> sourceRest = evaluateClip(source, nullptr, 0.0);
				for (const Shape& shape : shapes)
				{
					const Humanoid target(NAMINGS[2], shape);
					const Vector<mat3x4p> targetRest = evaluateClip(target, nullptr, 0.0);
					const glm::dmat3 turn = glm::mat3_cast(glm::angleAxis(glm::radians(shape.facing - sourceShape.facing), glm::dvec3(0.0, 1.0, 0.0)));
					const double scale = (shape.upperLeg + shape.lowerLeg) / (sourceShape.upperLeg + sourceShape.lowerLeg);
					World world;
					const RetargetReport report = world.system->getRetargetReport(source.skeleton, target.skeleton);
					if (!(glm::abs(std::remainder(double(report.turn) - glm::radians(shape.facing - sourceShape.facing), glm::two_pi<double>())) < 1e-5)) fail("a turn of %f", report.turn);
					if (!(glm::abs(report.movementScale - scale) < 1e-5)) fail("a movement scale of %f instead of %f", report.movementScale, scale);

					//at samples, because in between the parts of a rotation are interpolated, and there are not as many of them
					for (int i = 0; i < 24; ++i)
					{
						const double time = double((i / 2) * 5) / 60.0;
						AnimationClip* clip = clips[i % 2].get();
						const Vector<mat3x4p> s = evaluateClip(source, clip, time);
						const Vector<mat3x4p> t = evaluateClip(target, clip, time);

						const std::string sourceChest = "spine" + std::to_string(source.getLength("spine") - 1);
						const std::string sourceNeck = "neck" + std::to_string(source.getLength("neck") - 1);
						Vector<std::array<std::string, 4>> directions = { { "hips", "spine0", "hips", "spine0" }, { sourceNeck, "head", "neck0", "head" } };
						//a longer neck bends where the other one has no joint
						if (source.getLength("neck") == 1) directions.push_back({ sourceChest, "neck0", "spine1", "neck0" });
						const char* limbs[][2] = { { "shoulder", "upper arm" }, { "upper arm", "forearm" }, { "forearm", "hand" }, { "hand", "middle finger" }, { "upper leg", "lower leg" }, { "lower leg", "foot" } };
						for (const char* side : { " left", " right" })
						{
							for (const auto& limb : limbs) directions.push_back({ limb[0] + std::string(side), limb[1] + std::string(side), limb[0] + std::string(side), limb[1] + std::string(side) });
						}
						for (const std::array<std::string, 4>& bones : directions)
						{
							const glm::dvec3 expected = turn * glm::normalize(getPosition(s[source.find(bones[1])]) - getPosition(s[source.find(bones[0])]));
							const glm::dvec3 actual = glm::normalize(getPosition(t[target.find(bones[3])]) - getPosition(t[target.find(bones[2])]));
							if (!(glm::distance(expected, actual) < 1e-4)) fail("%s points %g away from the source", bones[2].c_str(), glm::distance(expected, actual));
						}

						//these stay flat when they are flat in the source
						const auto getTurnOfSource = [&](const std::string& part)
						{
							const uint32_t bone = source.find(part);
							return turn * getOrientation(s[bone]) * glm::transpose(getOrientation(sourceRest[bone])) * glm::transpose(turn);
						};
						const auto getTurnOfTarget = [&](const std::string& part)
						{
							const uint32_t bone = target.find(part);
							return getOrientation(t[bone]) * glm::transpose(getOrientation(targetRest[bone]));
						};
						for (const char* part : { "placement", "head", "foot left", "foot right", "toes left", "toes right" })
						{
							const double difference = getDifference(getTurnOfSource(part), getTurnOfTarget(part));
							if (!(difference < 1e-4)) fail("%s turned %g away from the source", part, difference);
						}
						//the last bones have no direction and keep the difference that their parent has
						for (const char* side : { " left", " right" })
						{
							const glm::dmat3 difference = glm::transpose(getTurnOfSource(std::string("hand") + side)) * getTurnOfTarget(std::string("hand") + side);
							for (const char* finger : { "thumb", "middle finger" })
							{
								const glm::dmat3 expected = getTurnOfSource(std::string(finger) + side) * difference;
								if (!(getDifference(expected, getTurnOfTarget(std::string(finger) + side)) < 1e-4)) fail("a finger turned another way");
							}
						}

						for (const char* part : { "placement", "hips" })
						{
							const glm::dvec3 movement = getPosition(s[source.find(part)]) - getPosition(sourceRest[source.find(part)]);
							const glm::dvec3 expected = getPosition(targetRest[target.find(part)]) + turn * movement * scale;
							if (!(glm::distance(expected, getPosition(t[target.find(part)])) < 1e-4)) fail("%s is %g away", part, glm::distance(expected, getPosition(t[target.find(part)])));
						}

						//without a match
						const uint32_t tail = target.find("other Tail.001");
						const auto getOffset = [&](const Vector<mat3x4p>& pose) { return glm::transpose(getOrientation(pose[target.find("hips")])) * (getPosition(pose[tail]) - getPosition(pose[target.find("hips")])); };
						if (!(glm::distance(getOffset(targetRest), getOffset(t)) < 1e-4)) fail("a bone without a match moved");
					}
				}
			}
		}

		void testOppositeDirections()
		{
			const vec3p up(0.f, 1.f, 0.f);
			for (const vec3p& direction : { up, -up, vec3p(1.f, 0.f, 0.f), vec3p(0.f, 0.f, -1.f) })
			{
				RCObjectPtr<Skeleton> source = makeSkeleton({ INVALID_BONE, 0, 1 }, { makeTransform(up), makeTransform(direction), makeTransform(direction) }, "a:part");
				RCObjectPtr<Skeleton> target = makeSkeleton({ INVALID_BONE, 0, 1 }, { makeTransform(up), makeTransform(-direction), makeTransform(-direction * 2.f) }, "b:part");
				RCObjectPtr<Skin> skin = makeSkin(target);
				//the first two move, their movement grows with the size
				const vec3p movements[] = { vec3p(0.3f, 0.2f, -0.1f), vec3p(-0.1f, 0.4f, 0.2f) };
				ClipBuilder builder;
				for (uint32_t bone = 0; bone < 2; ++bone)
				{
					Vector<float> translations;
					append(translations, source->getRestTransform(bone).translation + movements[bone]);
					builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f }, translations);
				}
				RCObjectPtr<AnimationClip> clip = builder.create(source, 1.f);
				const Vector<mat3x4p> matrices = evaluateClip(target, skin, clip, 0.5, [](AnimationSystem*) {});
				const double difference = glm::distance(getPosition(matrices[2]), glm::dvec3(up + direction * 3.f + 1.5f * (movements[0] + movements[1])));
				if (!(difference < 1e-5)) fail("the end is %g away", difference);
			}
		}

		void testMirroredRestPose()
		{
			const quatp none(1.f, 0.f, 0.f, 0.f);
			const Vector<vec3p> offsets = { vec3p(0.2f, 1.f, -0.1f), vec3p(0.5f, 0.3f, 0.2f), vec3p(0.1f, -0.4f, 0.6f), vec3p(0.f, 0.5f, 0.1f) };
			for (const vec3p& mirroring : { vec3p(-1.f, 1.f, 1.f), vec3p(1.f, -1.f, 1.f), vec3p(-1.f, 1.f, -1.f), vec3p(-1.f) })
			{
				Vector<BoneTransform> sourceRest, targetRest;
				for (size_t i = 0; i < offsets.size(); ++i)
				{
					sourceRest.push_back(makeTransform(offsets[i], none, i == 0 ? mirroring : vec3p(1.f)));
					targetRest.push_back(makeTransform(i == 0 ? offsets[i] : offsets[i] * mirroring));
				}
				RCObjectPtr<Skeleton> source = makeSkeleton({ INVALID_BONE, 0, 1, 2 }, sourceRest, "a:part");
				RCObjectPtr<Skeleton> target = makeSkeleton({ INVALID_BONE, 0, 1, 2 }, targetRest, "b:part");
				ClipBuilder builder;
				for (uint32_t bone = 0; bone < 3; ++bone)
				{
					Vector<float> rotations;
					append(rotations, glm::angleAxis(0.8f, glm::normalize(vec3p(0.3f + float(bone), 1.f, -0.6f))));
					builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f }, rotations);
				}
				RCObjectPtr<AnimationClip> clip = builder.create(source, 1.f);
				RCObjectPtr<Skin> sourceSkin = makeSkin(source);
				RCObjectPtr<Skin> targetSkin = makeSkin(target);
				const Vector<mat3x4p> expected = evaluateClip(source, sourceSkin, clip, 0.5, [](AnimationSystem*) {});
				const Vector<mat3x4p> actual = evaluateClip(target, targetSkin, clip, 0.5, [](AnimationSystem*) {});
				for (size_t i = 0; i < offsets.size(); ++i)
				{
					const double difference = glm::distance(getPosition(expected[i]), getPosition(actual[i]));
					if (!(difference < 1e-5)) fail("bone %zu is %g away", i, difference);
				}
			}
		}

		void testSpinesOfOtherLengths()
		{
			//of 2 and 4 bones
			const Humanoid source(NAMINGS[2], Shape());
			Shape shape;
			shape.axesSeed = 17;
			shape.spineBend = 0.1;
			const Humanoid target(NAMINGS[7], shape);
			RCObjectPtr<AnimationClip> clip = source.createClip(18, 1.f, 60.f);
			const Vector<mat3x4p> s = evaluateClip(source, clip, 0.5);
			const Vector<mat3x4p> t = evaluateClip(target, clip, 0.5);
			const Vector<mat3x4p> rest = evaluateClip(target, nullptr, 0.0);
			const glm::dvec3 expected = glm::normalize(getPosition(s[source.find("spine1")]) - getPosition(s[source.find("spine0")]));
			for (const char* part : { "spine0", "spine1" })
			{
				const uint32_t bone = target.find(part);
				const glm::dmat3 turn = getOrientation(t[bone]) * glm::transpose(getOrientation(rest[bone]));
				const glm::dvec3 actual = turn * glm::normalize(getPosition(rest[target.find("spine2")]) - getPosition(rest[bone]));
				if (!(glm::distance(expected, actual) < 1e-4)) fail("%s points %g away from the source", part, glm::distance(expected, actual));
			}

			//only a bone that the target doesn't have turns, all point the same way
			const vec3p up(0.f, 1.f, 0.f);
			RCObjectPtr<Skeleton> longChain = makeSkeleton({ INVALID_BONE, 0, 1, 2 }, { makeTransform(up), makeTransform(up), makeTransform(up), makeTransform(up) }, "a:part");
			const BoneDefinition bones[] = { { "part0", INVALID_BONE, makeTransform(up) }, { "part1", 0, makeTransform(up) }, { "part3", 1, makeTransform(up * 2.f) } };
			RCObjectPtr<Skeleton> shortChain = own(createSkeleton("short", bones, 3));
			RCObjectPtr<Skin> skin = makeSkin(shortChain);
			ClipBuilder builder;
			Vector<float> rotations;
			append(rotations, rotateZ(30.f));
			builder.add(2, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f }, rotations);
			RCObjectPtr<AnimationClip> turning = builder.create(longChain, 1.f);
			const Vector<mat3x4p> chain = evaluateClip(shortChain, skin, turning, 0.5, [](AnimationSystem*) {});
			const double difference = getDifference(getOrientation(chain[2]), glm::mat3_cast(glm::dquat(rotateZ(30.f))));
			if (!(difference < 1e-5)) fail("the end turned %g away", difference);
		}

		void testSimilarNames()
		{
			struct Names
			{
				const char* source;
				const char* target;
				bool isSame;
			};
			const Names names[] = { { "Bip001 Tail", "tail", true }, { "Bip001 Tail2", "Tail.002", true }, { "Tail.001", "Tail.002", false }, { "rig|DEF-Tail.L.003", "LeftTail3", true },
				{ "Tail_L", "Tail_R", false }, { "Prop01", "prop1", true }, { "Prop", "Tail", false } };
			for (const Names& pair : names)
			{
				const BoneDefinition source = { pair.source, INVALID_BONE, makeTransform(vec3p(0.f)) };
				const BoneDefinition target = { pair.target, INVALID_BONE, makeTransform(vec3p(1.f)) };
				RCObjectPtr<Skeleton> sourceSkeleton = own(createSkeleton("source", &source, 1));
				RCObjectPtr<Skeleton> targetSkeleton = own(createSkeleton("target", &target, 1));
				World world;
				const bool isSame = world.system->getRetargetReport(sourceSkeleton, targetSkeleton).matches[0].type == BoneMatchType::SIMILAR_NAME;
				if (isSame != pair.isSame) fail("%s and %s are%s the same", pair.source, pair.target, isSame ? "" : " not");
			}
		}

		void testRetargetSettings()
		{
			const Humanoid source(MIXAMO, Shape());
			Shape shape;
			shape.armAngle = 40.0;
			shape.upperLeg = 0.9;
			shape.lowerLeg = 0.84;
			const Humanoid target(NAMINGS[2], shape);
			World world;
			AnimationSystem* system = world.system.get();
			const RetargetReport before = system->getRetargetReport(source.skeleton, target.skeleton);
			check(before.id != 0 && before.id == system->getRetargetReport(source.skeleton, target.skeleton).id, "the id changed without a reason");
			check(system->getRetargetReport(target.skeleton, source.skeleton).id != before.id, "both directions have the same id");

			//what is refused changes nothing
			RetargetSettings settings;
			const BoneOverride wrongSource = { "Hand.L", "missing" };
			const BoneOverride wrongTarget = { "missing", "mixamorig:Head" };
			const char* wrongBone = "missing";
			settings.overrideCount = 1;
			for (const BoneOverride* wrong : { &wrongSource, &wrongTarget })
			{
				settings.overrides = wrong;
				check(!system->setRetargetSettings(source.skeleton, target.skeleton, settings), "a missing bone was accepted");
			}
			settings = RetargetSettings();
			settings.movingBones = &wrongBone;
			settings.movingBoneCount = 1;
			check(!system->setRetargetSettings(source.skeleton, target.skeleton, settings), "a missing moving bone was accepted");
			check(system->getRetargetReport(source.skeleton, target.skeleton).id == before.id, "refused settings changed something");
			const Humanoid equal(MIXAMO, Shape());
			check(!system->setRetargetSettings(source.skeleton, equal.skeleton, RetargetSettings()), "settings for equal skeletons were accepted");
			const RetargetReport none = system->getRetargetReport(source.skeleton, equal.skeleton);
			check(none.id == 0 && none.matches == nullptr && none.movementScale == 1.f, "equal skeletons are retargeted");

			//the left arm follows the right one, the head nothing, and the tail moves like the end of the head
			const BoneOverride overrides[] = { { "UpperArm.L", "mixamorig:RightArm" }, { "Head", nullptr }, { "Tail.001", "mixamorig:HeadTop_End" } };
			const char* movingBone = "Tail.001";
			settings.overrides = overrides;
			settings.overrideCount = 3;
			settings.movingBones = &movingBone;
			settings.findTurn = false;
			settings.turn = 1.25f;
			check(system->setRetargetSettings(source.skeleton, target.skeleton, settings), "settings were refused");
			const RetargetReport report = system->getRetargetReport(source.skeleton, target.skeleton);
			check(report.id != before.id && report.turn == 1.25f && glm::abs(report.movementScale - 2.f) < 1e-5f, "wrong report");
			const uint32_t head = target.find("head");
			const uint32_t arm = target.find("upper arm left");
			const uint32_t tail = target.find("other Tail.001");
			check(report.matches[arm].sourceBone == source.find("upper arm right") && report.matches[arm].type == BoneMatchType::SETTINGS, "the override has no effect");
			check(report.matches[head].sourceBone == INVALID_BONE && report.matches[head].type == BoneMatchType::NONE, "the bone still has a match");
			check(report.matches[tail].sourceBone == source.find("other mixamorig:HeadTop_End"), "the tail has no match");

			//only the end of the head moves, relative to the hips
			ClipBuilder builder;
			const vec3p rest = source.skeleton->getRestTransform(source.find("other mixamorig:HeadTop_End")).translation;
			Vector<float> translations;
			append(translations, rest);
			append(translations, rest + vec3p(0.f, 0.5f, 1.f));
			builder.add(source.find("other mixamorig:HeadTop_End"), ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, { 0.f, 1.f }, translations);
			RCObjectPtr<AnimationClip> clip = builder.create(source.skeleton, 1.f);
			for (bool isMoving : { false, true })
			{
				settings.movingBoneCount = isMoving ? 1 : 0;
				const Vector<mat3x4p> matrices = evaluateClip(target.skeleton, target.skin, clip, 0.5, [&](AnimationSystem* other) { other->setRetargetSettings(source.skeleton, target.skeleton, settings); });
				const glm::dvec3 expected = getPosition(evaluateClip(target, nullptr, 0.0)[tail]) + (isMoving ? glm::angleAxis(1.25, glm::dvec3(0.0, 1.0, 0.0)) * glm::dvec3(0.0, 0.5, 1.0) : glm::dvec3(0.0));
				if (!(glm::distance(expected, getPosition(matrices[tail])) < 1e-5)) fail("the tail is %g away", glm::distance(expected, getPosition(matrices[tail])));
			}

			//only the bones that the clip turns, or that point elsewhere in the rest pose, replace what is below a layer
			ClipBuilder kneeBuilder;
			Vector<float> rotations;
			append(rotations, rotateZ(45.f));
			kneeBuilder.add(source.find("lower leg left"), ChannelPath::ROTATION, ChannelInterpolation::LINEAR, { 0.f }, rotations);
			RCObjectPtr<AnimationClip> kneeClip = kneeBuilder.create(source.skeleton, 1.f);
			RCObjectPtr<AnimationClip> bodyClip = target.createClip(9, 1.f, 60.f);
			RCObjectPtr<Animator> animator = world.createAnimator(target.skeleton, target.skin);
			animator->play(bodyClip, makeSettings(false));
			animator->play(kneeClip, makeSettings(true), animator->addLayer(LayerMode::OVERRIDE, nullptr, 1.f));
			system->setRetargetSettings(source.skeleton, target.skeleton, RetargetSettings());
			const Vector<mat3x4p> layered = world.evaluate(0.4);
			const Vector<mat3x4p> body = evaluateClip(target, bodyClip, 0.4);
			for (const char* part : { "hips", "upper leg left", "upper leg right", "lower leg right", "foot right" })
			{
				const uint32_t bone = target.find(part);
				if (!(getDifference(toMatrix(body[bone]), layered[bone]) < 1e-5)) fail("%s was replaced", part);
			}
			check(getDifference(toMatrix(body[target.find("foot left")]), layered[target.find("foot left")]) > 1e-2, "the layer has no effect");
		}

		void testRetargetSettingsWhilePlaying()
		{
			const Humanoid source(UNREAL, Shape());
			Shape shape;
			shape.upperLeg = 0.6;
			shape.axesSeed = 3;
			const Humanoid target(MIXAMO, shape);
			RCObjectPtr<AnimationClip> clip = source.createClip(12, 2.f, 50.f);
			RCObjectPtr<AnimationClip> second = source.createClip(13, 2.f, 50.f);
			RCObjectPtr<AnimationClip> ownClip = target.createClip(14, 2.f, 50.f);
			const BoneOverride overrides[] = { { "mixamorig:LeftArm", "upperarm_r" }, { "mixamorig:Neck", nullptr } };
			RetargetSettings changed;
			changed.overrides = overrides;
			changed.overrideCount = 2;
			changed.findTurn = false;
			changed.turn = 0.7f;

			const auto play = [&](Animator* animator)
			{
				animator->play(clip, makeSettings(true));
				animator->play(second, makeSettings(true, 1.f, 0.f, 1.f));
				PlaySettings settings;
				settings.referenceClip = second.get();
				settings.referenceTime = 0.5f;
				animator->play(clip, settings, animator->addLayer(LayerMode::ADDITIVE, nullptr, 0.5f));
			};
			//with the settings from the beginning
			const auto evaluate = [&](const RetargetSettings& settings)
			{
				World world;
				world.system->setRetargetSettings(source.skeleton, target.skeleton, settings);
				RCObjectPtr<Animator> animator = world.createAnimator(target.skeleton, target.skin);
				play(animator.get());
				return world.evaluate(0.3);
			};

			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(target.skeleton, target.skin);
			RCObjectPtr<Animator> other = world.createAnimator(target.skeleton, target.skin);
			other->play(ownClip, makeSettings(true));
			play(animator.get());
			world.evaluate(0.3);
			//also while the clock is stopped, and without an update in between
			world.system->setRetargetSettings(source.skeleton, target.skeleton, RetargetSettings());
			world.system->setRetargetSettings(source.skeleton, target.skeleton, changed);
			Vector<mat3x4p> matrices = world.evaluate(0.3);
			check(matrices.size() == target.getBoneCount(), "not only the retargeted pose was evaluated again");
			check(areIdentical(matrices, evaluate(changed)), "the new settings give another pose when they come later");
			check(getDifference(evaluate(changed), evaluate(RetargetSettings())) > 0.01, "the settings have no effect");
			world.system->setRetargetSettings(source.skeleton, target.skeleton, RetargetSettings());
			check(areIdentical(world.evaluate(0.3), evaluate(RetargetSettings())), "the old settings give another pose the second time");

			//an equal skeleton is the same target
			const Humanoid copy(MIXAMO, shape);
			world.system->setRetargetSettings(source.skeleton, copy.skeleton, changed);
			check(areIdentical(world.evaluate(0.3), evaluate(changed)), "the settings for an equal skeleton have no effect");

			//movement from before the change stays as it was
			World moving;
			RCObjectPtr<Animator> mover = moving.createAnimator(target.skeleton, target.skin);
			RootMotionSettings rootMotion;
			rootMotion.mode = RootMotionMode::EXTRACT;
			mover->setRootMotion(rootMotion);
			mover->play(clip, makeSettings(true));
			moving.evaluate(0.0);
			moving.system->setTime(0.5);
			moving.system->setRetargetSettings(source.skeleton, target.skeleton, changed);
			const AnimationUpdateResult result = moving.update(0.f);
			const vec3p movement = result.rootMotionCount == 1 ? result.rootMotions[0].translation : vec3p(0.f);
			const uint32_t hips = target.find("hips");
			const glm::dvec3 expected = getPosition(evaluateClip(target, clip, 0.5)[hips]) - getPosition(evaluateClip(target, clip, 0.0)[hips]);
			if (!(glm::distance(glm::dvec3(expected.x, 0.0, expected.z), glm::dvec3(movement)) < 1e-4)) fail("moved by %f, %f instead of %f, %f", movement.x, movement.z, expected.x, expected.z);
		}

		//the same clip with keys for the target, made from what the retargeted one shows
		RCObjectPtr<AnimationClip> bake(const Humanoid& target, AnimationClip* clip)
		{
			const Skeleton& skeleton = *target.skeleton;
			World world;
			RCObjectPtr<Animator> animator = world.createAnimator(target.skeleton, target.skin);
			animator->play(clip, makeSettings(false));
			Vector<Vector<float>> rotations(skeleton.getBoneCount());
			Vector<float> times, translations;
			const int count = int(std::round(clip->getDuration() * 60.f));
			for (int i = 0; i <= count; ++i)
			{
				times.push_back(clip->getDuration() * float(i) / float(count));
				const Vector<mat3x4p> matrices = world.evaluate(clip->getDuration() * double(i) / double(count));
				for (uint32_t bone = 0; bone < matrices.size(); ++bone)
				{
					const glm::dmat3 parent = skeleton.getParent(bone) != INVALID_BONE ? getOrientation(matrices[skeleton.getParent(bone)]) : glm::dmat3(1.0);
					append(rotations[bone], quatp(glm::quat_cast(glm::transpose(parent) * getOrientation(matrices[bone]))));
					if (bone == target.find("hips")) append(translations, vec3p(glm::transpose(parent) * getPosition(matrices[bone])));
				}
			}
			ClipBuilder builder;
			for (uint32_t bone = 0; bone < rotations.size(); ++bone) builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, rotations[bone]);
			builder.add(target.find("hips"), ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, times, translations);
			return builder.create(target.skeleton, clip->getDuration());
		}

		void testBakedClips()
		{
			Shape sourceShape;
			sourceShape.isPlaced = true;
			sourceShape.axesSeed = 21;
			sourceShape.facing = 180.0;
			const Humanoid source(UNREAL, sourceShape);
			Shape shape;
			shape.upperLeg = 0.6;
			shape.armAngle = 30.0;
			shape.axesSeed = 22;
			const Humanoid target(MIXAMO, shape);
			Vector<RCObjectPtr<AnimationClip>> clips, baked;
			for (uint32_t i = 0; i < 3; ++i)
			{
				clips.push_back(source.createClip(40 + i, 1.f + 0.5f * float(i), 60.f));
				baked.push_back(bake(target, clips.back()));
			}

			const char* maskedBone = target.skeleton->getBoneName(target.find("spine1"));
			RCObjectPtr<BoneMask> mask = own(createBoneMask(target.skeleton, &maskedBone, nullptr, 1));
			const auto evaluate = [&](const Vector<RCObjectPtr<AnimationClip>>& used, double time, glm::dvec3& movement)
			{
				World world;
				RCObjectPtr<Animator> animator = world.createAnimator(target.skeleton, target.skin);
				RootMotionSettings rootMotion;
				rootMotion.mode = RootMotionMode::EXTRACT;
				animator->setRootMotion(rootMotion);
				const MixEntry entries[] = { { used[0].get(), 0.4f, 0.f }, { used[1].get(), 0.6f, 0.2f } };
				animator->playMix(entries, 2, makeSettings(true));
				animator->play(used[2].get(), makeSettings(true, 1.f, 0.3f), animator->addLayer(LayerMode::OVERRIDE, mask, 0.7f));
				PlaySettings settings;
				settings.referenceClip = used[1].get();
				settings.referenceTime = 0.25f;
				animator->play(used[0].get(), settings, animator->addLayer(LayerMode::ADDITIVE, nullptr, 0.3f));
				world.evaluate(0.0);
				animator->play(used[2].get(), makeSettings(true, 1.f, 0.f, 0.5f));
				world.system->setTime(time);
				const AnimationUpdateResult result = world.update(0.f);
				movement = result.rootMotionCount == 1 ? glm::dvec3(result.rootMotions[0].translation) : glm::dvec3(0.0);
				Vector<mat3x4p> matrices;
				matrices.assign(result.poses[0].jointMatrices, result.poses[0].jointMatrices + result.poses[0].jointCount);
				return matrices;
			};
			for (double time : { 0.2, 0.45, 1.3 })
			{
				glm::dvec3 expectedMovement, movement;
				const double difference = getDifference(evaluate(baked, time, expectedMovement), evaluate(clips, time, movement));
				if (!(difference < 1e-4)) fail("difference %g at %.2f s", difference, time);
				if (!(glm::distance(expectedMovement, movement) < 1e-4) || !(glm::length(movement) > 0.01)) fail("root motion differs by %g at %.2f s", glm::distance(expectedMovement, movement), time);
			}
		}

		//characters of 60 bones that play a few clips at different times and speeds
		struct Crowd
		{
			static constexpr size_t BONE_COUNT = 60;

			Crowd(size_t threadCount, uint32_t seed, size_t animatorCount)
				:world(threadCount)
			{
				Random random(seed);
				Vector<uint32_t> parents;
				Vector<BoneTransform> rest;
				Vector<mat4p> inverseBind;
				for (size_t i = 0; i < BONE_COUNT; ++i)
				{
					parents.push_back(i == 0 ? INVALID_BONE : uint32_t(i - 1 - random.index(glm::min(i, size_t(4)))));
					rest.push_back(makeTransform(random.vector(-0.2f, 0.2f), random.rotation()));
					inverseBind.push_back(glm::translate(mat4p(1.f), random.vector(-1.f, 1.f)));
				}
				skeleton = makeSkeleton(parents, rest);
				skin = makeSkin(skeleton, inverseBind.data());
				Random otherRandom(seed + 100);
				for (BoneTransform& transform : rest)
				{
					//only a bit different, so that blending with the other clips doesn't meet opposite rotations
					const quatp turn = glm::angleAxis(otherRandom.range(0.f, 0.1f), glm::normalize(otherRandom.vector(0.1f, 1.f)));
					transform = makeTransform(transform.translation * otherRandom.range(0.5f, 1.5f), turn * transform.rotation);
				}
				otherSkeleton = makeSkeleton(parents, rest, "rig|Bone_");

				Vector<vec3p> positions;
				Vector<SkinnedVertex> vertices;
				for (size_t i = 0; i < BONE_COUNT * 4; ++i)
				{
					positions.push_back(random.vector(-1.f, 1.f));
					vertices.push_back({ { uint16_t(i % BONE_COUNT), 0, 0, 0 }, { 65535, 0, 0, 0 } });
				}
				skin->addGeometry(positions.data(), vertices[0].joints, 4, positions.size());

				for (int i = 0; i < 6; ++i)
				{
					//two of them are retargeted
					clips.push_back(createClip(random, random.range(0.7f, 3.f), i < 4 ? skeleton : otherSkeleton));
				}

				for (size_t i = 0; i < animatorCount; ++i)
				{
					animators.push_back(world.createAnimator(skeleton, skin));
					PlaySettings settings;
					settings.loop = random.index(5) != 0;
					settings.speed = random.range(-1.5f, 1.5f);
					settings.startTime = random.range(0.f, 0.7f);
					animators.back()->play(clips[random.index(clips.size())], settings);
				}
			}

			static RCObjectPtr<AnimationClip> createClip(Random& random, float duration, Skeleton* skeleton)
			{
				Vector<float> times;
				for (float time = 0.f; time < duration; time += 1.f / 30.f) times.push_back(time);
				ClipBuilder builder;
				for (uint32_t bone = 0; bone < BONE_COUNT; ++bone)
				{
					Vector<float> rotations, translations;
					for (size_t k = 0; k < times.size(); ++k)
					{
						append(rotations, random.rotation());
						append(translations, random.vector(-1.f, 1.f));
					}
					builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, rotations);
					if (bone == 0) builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, times, translations);
				}
				return builder.create(skeleton, duration);
			}

			//one group for every second animator
			void createGroup(uint32_t maxUniquePoses, float speedTolerance)
			{
				SkinningGroupSettings settings;
				settings.maxUniquePoses = maxUniquePoses;
				settings.speedTolerance = speedTolerance;
				settings.updateRate = 25.f;
				RCObjectPtr<SkinningGroup> group = own(world.system->createSkinningGroup(settings));
				for (size_t i = 0; i < animators.size(); i += 2) animators[i]->setSkinningGroup(group);
			}

			void setRootMotion(size_t animator, bool withTurning)
			{
				RootMotionSettings settings;
				settings.mode = RootMotionMode::EXTRACT;
				settings.withTurning = withTurning;
				animators[animator]->setRootMotion(settings);
			}

			//with a fade, on a random animator
			void playRandomClip(Random& random)
			{
				Animator* animator = animators[random.index(animators.size())].get();
				AnimationClip* clip = random.index(8) == 0 ? nullptr : clips[random.index(clips.size())].get();
				float speed = random.range(-1.5f, 1.5f);
				float startTime = random.range(0.f, 0.7f);
				animator->play(clip, makeSettings(random.index(5) != 0, speed, startTime, random.range(0.01f, 0.4f)));
			}

			//anything that changes a mix or a layer above the base, always with a fade
			void changeRandomLayer(Random& random)
			{
				Animator* animator = animators[random.index(animators.size())].get();
				const uint32_t layer = uint32_t(random.index(animator->getLayerCount()));
				const float fadeDuration = random.range(0.01f, 0.4f);
				PlaySettings settings = makeSettings(random.index(2) != 0, random.range(-1.5f, 1.5f), random.range(0.f, 0.7f), fadeDuration);
				settings.holdAtEnd = random.index(3) == 0;
				settings.referenceClip = random.index(2) != 0 ? clips[random.index(clips.size())].get() : nullptr;
				settings.referenceTime = 0.25f * float(random.index(3));
				MixEntry entries[3];
				float weights[3];
				for (int i = 0; i < 3; ++i)
				{
					entries[i] = { clips[random.index(clips.size())].get(), random.range(0.01f, 1.f), random.index(2) != 0 ? 0.f : random.range(-1.f, 1.f) };
					weights[i] = random.index(3) != 0 ? random.range(0.f, 1.f) : 0.f;
				}

				switch (random.index(6))
				{
				case 0:
					animator->playMix(entries, 1 + random.index(3), settings, layer);
					break;
				case 1:
					animator->setMixWeights(weights, animator->getClipCount(layer), fadeDuration, layer);
					break;
				case 2:
					animator->setSpeed(settings.speed, layer);
					break;
				case 3:
					if (animator->getLayerCount() < 4)
					{
						const char* bones[] = { skeleton->getBoneName(random.index(BONE_COUNT)), skeleton->getBoneName(random.index(BONE_COUNT)) };
						RCObjectPtr<BoneMask> mask = own(createBoneMask(skeleton, bones, weights, 2));
						animator->addLayer(random.index(2) != 0 ? LayerMode::ADDITIVE : LayerMode::OVERRIDE, random.index(3) != 0 ? mask.get() : nullptr, random.range(0.f, 1.f));
					}
					break;
				case 4:
					if (layer > 0) animator->setLayerWeight(layer, random.range(0.f, 1.f), fadeDuration);
					break;
				default:
					animator->play(random.index(4) != 0 ? entries[0].clip : nullptr, settings, layer);
				}
			}

			//all matrices, also those of poses that didn't change
			Vector<mat3x4p> update(float seconds)
			{
				collect(world.update(seconds));
				return m_matrices;
			}

			Vector<mat3x4p> evaluate(double time)
			{
				world.system->setPlaying(false);
				world.system->setTime(time);
				collect(world.update(0.f));
				return m_matrices;
			}

			World world;
			RCObjectPtr<Skeleton> skeleton;
			RCObjectPtr<Skeleton> otherSkeleton;
			RCObjectPtr<Skin> skin;
			Vector<RCObjectPtr<AnimationClip>> clips;
			Vector<RCObjectPtr<Animator>> animators;
			Vector<AABB> bounds;
			Vector<std::pair<Animator*, Matrix>> rootMotions; //of the last update

		private:
			void collect(const AnimationUpdateResult& result)
			{
				rootMotions.clear();
				for (size_t i = 0; i < result.rootMotionCount; ++i) rootMotions.push_back({ result.rootMotions[i].animator, toMatrix(result.rootMotions[i]) });
				for (size_t i = 0; i < result.poseCount; ++i)
				{
					const PoseUpdate& pose = result.poses[i];
					if (pose.pose >= bounds.size())
					{
						m_matrices.resize((pose.pose + 1) * BONE_COUNT);
						bounds.resize(pose.pose + 1);
					}
					std::copy(pose.jointMatrices, pose.jointMatrices + pose.jointCount, m_matrices.begin() + pose.pose * BONE_COUNT);
					bounds[pose.pose] = pose.bounds;
				}
			}

			Vector<mat3x4p> m_matrices;
		};

		void testThreads()
		{
			constexpr size_t POSE_COUNT = 1000;
			Crowd one(1, 3, POSE_COUNT);
			Crowd eight(8, 3, POSE_COUNT);
			Random randomOne(10);
			Random randomEight(10);
			for (size_t i = 0; i < POSE_COUNT; i += 3)
			{
				one.setRootMotion(i, true);
				eight.setRootMotion(i, true);
			}
			one.createGroup(3, 1.f);
			eight.createGroup(3, 1.f);
			for (int frame = 0; frame < 20; ++frame)
			{
				for (int i = 0; i < 200; ++i)
				{
					one.playRandomClip(randomOne);
					eight.playRandomClip(randomEight);
					one.changeRandomLayer(randomOne);
					eight.changeRandomLayer(randomEight);
				}
				Vector<mat3x4p> expected = one.update(0.0171f);
				Vector<mat3x4p> matrices = eight.update(0.0171f);
				if (!areIdentical(expected, matrices)) fail("frame %d: the matrices differ", frame);
				if (one.rootMotions.empty() || one.rootMotions.size() != eight.rootMotions.size()) fail("frame %d: %zu and %zu root motions", frame, one.rootMotions.size(), eight.rootMotions.size());
				for (size_t i = 0; i < one.rootMotions.size() && i < eight.rootMotions.size(); ++i)
				{
					if (getDifference(one.rootMotions[i].second, eight.rootMotions[i].second) != 0.0) fail("frame %d: root motion %zu differs", frame, i);
				}
				if (one.world.system->getStats().sharedPoseCount < 5) fail("frame %d: hardly anyone shares", frame);
				for (size_t i = 0; i < one.bounds.size(); ++i)
				{
					if (one.bounds[i].min != eight.bounds[i].min || one.bounds[i].max != eight.bounds[i].max) fail("frame %d: the bounds of pose %zu differ", frame, i);
				}
			}
		}

		void measure()
		{
			constexpr size_t POSE_COUNT = 1000;
			constexpr int FRAME_COUNT = 300;
			const struct
			{
				const char* name;
				size_t threadCount;
				bool isFading;
				bool hasRootMotion;
				bool isMixed; //two clips, a layer on some of the bones and an additive one
			} cases[] =
			{
				{ "one clip", 1, false, false, false }, { "fade", 1, true, false, false }, { "fade with root motion", 1, true, true, false }, { "mix and two layers", 1, false, false, true },
				{ "one clip", 8, false, false, false }, { "one clip with root motion", 8, false, true, false }, { "fade", 8, true, false, false }, { "fade with root motion", 8, true, true, false },
				{ "mix and two layers", 8, false, false, true }, { "mix and two layers with root motion", 8, false, true, true }
			};
			for (const auto& measured : cases)
			{
				const size_t threadCount = measured.threadCount;
				Crowd crowd(threadCount, 4, POSE_COUNT);
				crowd.world.update(0.f);
				const char* maskedBone = "bone20";
				RCObjectPtr<BoneMask> mask = own(createBoneMask(crowd.skeleton, &maskedBone, nullptr, 1));
				for (size_t i = 0; i < POSE_COUNT; ++i)
				{
					if (measured.isMixed)
					{
						auto getClip = [&](size_t index) { return crowd.clips[(i + index) % crowd.clips.size()].get(); };
						const MixEntry entries[] = { { getClip(0), 0.4f, 0.f }, { getClip(1), 0.6f, 0.f } };
						Animator* animator = crowd.animators[i].get();
						animator->playMix(entries, 2, PlaySettings());
						animator->play(getClip(2), PlaySettings(), animator->addLayer(LayerMode::OVERRIDE, mask, 1.f));
						animator->play(getClip(3), PlaySettings(), animator->addLayer(LayerMode::ADDITIVE, nullptr, 0.5f));
					}
					if (measured.hasRootMotion) crowd.setRootMotion(i, true);
					if (measured.isFading) crowd.animators[i]->play(crowd.clips[i % crowd.clips.size()], makeSettings(true, 1.f, 0.f, 1000.f));
				}
				Vector<double> times; //per pose, clips that have ended are not evaluated anymore
				for (int frame = 0; frame < FRAME_COUNT; ++frame)
				{
					auto start = std::chrono::steady_clock::now();
					size_t poseCount = crowd.world.update(0.0171f).poseCount;
					times.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / double(poseCount));
				}
				std::sort(times.begin(), times.end());
				double median = times[times.size() / 2];
				printf("    %s, %zu thread%s: %.2f us per pose of %zu bones, %.2f ms for 1000 poses\n", measured.name, threadCount, threadCount == 1 ? "" : "s", median, Crowd::BONE_COUNT, median);
			}

			//characters that share, one of a thousand changes in every frame
			const std::pair<const char*, float> groups[] = { { "without a group", 0.f }, { "in a group", 0.f }, { "in a group with 15 updates per second", 15.f } };
			for (const auto& [name, updateRate] : groups)
			{
				const bool isGrouped = name != groups[0].first;
				Crowd crowd(8, 4, POSE_COUNT);
				SkinningGroupSettings settings;
				settings.updateRate = updateRate;
				RCObjectPtr<SkinningGroup> group = own(crowd.world.system->createSkinningGroup(settings));
				Random random(6);
				for (RCObjectPtr<Animator>& animator : crowd.animators)
				{
					if (isGrouped) animator->setSkinningGroup(group);
					animator->play(crowd.clips[0], makeSettings(true, 1.f, random.range(0.f, 1.f)));
				}
				crowd.world.update(0.f);
				Vector<double> times;
				size_t poseCount = 0;
				for (int frame = 0; frame < FRAME_COUNT; ++frame)
				{
					auto start = std::chrono::steady_clock::now();
					crowd.animators[random.index(POSE_COUNT)]->play(crowd.clips[0], makeSettings(true, 1.f, random.range(0.f, 1.f), 0.3f));
					poseCount += crowd.world.update(0.0171f).poseCount;
					times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
				}
				std::sort(times.begin(), times.end());
				printf("    1000 characters %s, 8 threads: %zu poses and %.3f ms per update\n", name, poseCount / FRAME_COUNT, times[times.size() / 2]);
			}

			//the update that converts new clips
			for (size_t threadCount : { 1, 8 })
			{
				for (bool isRetargeted : { false, true })
				{
					constexpr size_t CLIP_COUNT = 64;
					Crowd crowd(threadCount, 4, CLIP_COUNT);
					crowd.world.update(0.f);
					Random random(5);
					for (size_t i = 0; i < CLIP_COUNT; ++i)
					{
						crowd.animators[i]->play(Crowd::createClip(random, 5.f, isRetargeted ? crowd.otherSkeleton : crowd.skeleton), makeSettings(true));
					}
					auto start = std::chrono::steady_clock::now();
					crowd.world.update(0.f);
					const double time = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
					printf("    %zu %s of 5 s, %zu thread%s: %.2f ms per clip\n", CLIP_COUNT, isRetargeted ? "retargeted clips" : "clips", threadCount, threadCount == 1 ? "" : "s", time / double(CLIP_COUNT));
				}
			}
		}

		size_t m_errorCount = 0;
	};
}

int main()
{
	bool passed = AnimationTest().run();
	printf("%s\n", passed ? "PASSED" : "FAILED");
	return passed ? 0 : 1;
}
