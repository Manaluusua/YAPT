//Plays clips on skeletons that are made in code and compares the joint matrices and bounds with values that are known or calculated here
//in double precision. Prints one line per test and exits with 0 when all of them pass. Release builds also print how long a pose takes.

#include <Animation/AnimationClip.h>
#include <Animation/AnimationSystem.h>
#include <Animation/Animator.h>
#include <Animation/Skeleton.h>
#include <Animation/Skin.h>
#include <Common/JobSystem.h>
#include <Common/RCObjectPtr.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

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

	Matrix toMatrix(const mat4p& matrix)
	{
		Matrix result;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c) result.m[r][c] = matrix[c][r];
		}
		return result;
	}

	double getDifference(const Matrix& expected, const mat3x4p& actual)
	{
		double largest = 1.0;
		double difference = 0.0;
		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 4; ++c)
			{
				largest = std::max(largest, std::abs(expected.m[r][c]));
				difference = std::max(difference, std::abs(expected.m[r][c] - actual.rows[r][c]));
			}
		}
		return difference / largest;
	}

	BoneTransform makeTransform(const vec3p& translation, const quatp& rotation = quatp(1.f, 0.f, 0.f, 0.f), const vec3p& scale = vec3p(1.f))
	{
		return { rotation, translation, scale };
	}

	quatp rotateZ(float degrees)
	{
		return glm::angleAxis(glm::radians(degrees), vec3p(0.f, 0.f, 1.f));
	}

	RCObjectPtr<Skeleton> makeSkeleton(const std::vector<uint32_t>& parents, const std::vector<BoneTransform>& rest, const char* prefix = "bone")
	{
		std::vector<std::string> names;
		std::vector<BoneDefinition> bones;
		for (size_t i = 0; i < parents.size(); ++i) names.push_back(prefix + std::to_string(i));
		for (size_t i = 0; i < parents.size(); ++i) bones.push_back({ names[i].c_str(), parents[i], rest[i] });
		return own(createSkeleton("test", bones.data(), bones.size()));
	}

	//one joint per bone
	RCObjectPtr<Skin> makeSkin(Skeleton* skeleton, const mat4p* inverseBindMatrices = nullptr)
	{
		std::vector<uint32_t> joints;
		for (size_t i = 0; i < skeleton->getBoneCount(); ++i) joints.push_back(uint32_t(i));
		return own(createSkin(skeleton, joints.data(), inverseBindMatrices, joints.size()));
	}

	class ClipBuilder
	{
	public:
		void add(uint32_t bone, ChannelPath path, ChannelInterpolation interpolation, const std::vector<float>& times, const std::vector<float>& values)
		{
			m_channels.push_back({ bone, path, interpolation, times, values });
		}

		RCObjectPtr<AnimationClip> create(Skeleton* skeleton, float duration, const char* name = "clip") const
		{
			std::vector<AnimationChannelDefinition> definitions;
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
			std::vector<float> times;
			std::vector<float> values;
		};
		std::vector<Channel> m_channels;
	};

	void append(std::vector<float>& values, const vec3p& v) { values.insert(values.end(), { v.x, v.y, v.z }); }
	void append(std::vector<float>& values, const quatp& q) { values.insert(values.end(), { q.x, q.y, q.z, q.w }); }

	struct SkinnedVertex
	{
		uint16_t joints[4];
		uint16_t weights[4];
	};

	//a system with the job system that a scene would give it
	class World
	{
	public:
		explicit World(size_t threadCount = 4)
			:system(own(createAnimationSystem()))
		{
			m_jobs.init(AnimationSystem::MAX_JOBS_PER_UPDATE, 0, threadCount);
		}

		AnimationUpdateResult update(float seconds)
		{
			m_jobs.reset();
			return system->update(seconds, &m_jobs);
		}

		RCObjectPtr<Animator> createAnimator(Skeleton* skeleton, Skin* skin)
		{
			return own(system->createAnimator(skeleton, &skin, 1));
		}

		//the pose at a time of the clock
		std::vector<mat3x4p> evaluate(double time)
		{
			system->setPlaying(false);
			system->setTime(time);
			AnimationUpdateResult result = update(0.f);
			std::vector<mat3x4p> matrices;
			for (size_t i = 0; i < result.poseCount; ++i)
			{
				matrices.insert(matrices.end(), result.poses[i].jointMatrices, result.poses[i].jointMatrices + result.poses[i].jointCount);
			}
			return matrices;
		}

		RCObjectPtr<AnimationSystem> system;

	private:
		JobSystem m_jobs;
	};

	bool areIdentical(const std::vector<mat3x4p>& a, const std::vector<mat3x4p>& b)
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
				{ "pose ids", &AnimationTest::testPoseIds },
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
			std::vector<mat3x4p> matrices = world.evaluate(time);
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
			std::vector<float> rotations;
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
			std::vector<float> values;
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
				std::vector<uint32_t> parents;
				std::vector<BoneTransform> rest;
				std::vector<mat4p> inverseBind;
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
				std::vector<std::vector<BoneTransform>> frames(FRAME_COUNT, rest);
				std::vector<float> times;
				for (size_t i = 0; i < FRAME_COUNT; ++i) times.push_back(float(i / 30.0));
				ClipBuilder builder;
				for (uint32_t bone = 0; bone < BONE_COUNT; ++bone)
				{
					if (bone % 3 == 2) continue;
					std::vector<float> rotations, translations, scales;
					for (std::vector<BoneTransform>& frame : frames)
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

		void compareWithReference(const std::vector<mat3x4p>& matrices, const std::vector<uint32_t>& parents, const std::vector<BoneTransform>& pose, const std::vector<mat4p>& inverseBind)
		{
			if (matrices.size() != pose.size())
			{
				fail("%zu matrices for %zu joints", matrices.size(), pose.size());
				return;
			}
			std::vector<Matrix> bones;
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
				std::vector<uint32_t> parents;
				std::vector<BoneTransform> rest;
				for (size_t i = 0; i < JOINT_COUNT; ++i)
				{
					parents.push_back(i == 0 ? INVALID_BONE : uint32_t(random.index(i)));
					rest.push_back(makeTransform(vec3p(0.f)));
				}
				RCObjectPtr<Skeleton> skeleton = makeSkeleton(parents, rest);
				RCObjectPtr<Skin> skin = makeSkin(skeleton);

				//two meshes. The last joint moves nothing, and unused influences have joints that don't exist.
				std::vector<vec3p> positions;
				std::vector<SkinnedVertex> vertices;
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
				std::vector<RCObjectPtr<Animator>> animators;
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
						std::vector<float> rotation, translation, scale;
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

		void checkVerticesInside(const PoseUpdate& pose, const std::vector<vec3p>& positions, const std::vector<SkinnedVertex>& vertices, size_t blocksPerVertex)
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
			std::vector<mat3x4p> expected = reference.evaluate(3.75);
			for (double step : { 0.25, 0.125, 0.0078125 })
			{
				Crowd crowd(1, 5, 20);
				std::vector<mat3x4p> matrices;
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

			//clips of an equal skeleton can be played, others are refused and the old clip goes on
			RCObjectPtr<Skeleton> equal = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) });
			RCObjectPtr<Skeleton> otherName = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f)) }, "other");
			RCObjectPtr<Skeleton> otherRest = makeSkeleton({ INVALID_BONE }, { makeTransform(vec3p(0.f, 0.1f, 0.f)) });
			RCObjectPtr<AnimationClip> equalClip = ClipBuilder().create(equal, 1.f);
			mover.animator->play(equalClip, PlaySettings());
			for (Skeleton* skeleton : { otherName.get(), otherRest.get() })
			{
				mover.animator->play(ClipBuilder().create(skeleton, 1.f), PlaySettings());
				check(mover.animator->getClip() == equalClip.get(), "the clip of another skeleton was accepted");
				Skin* skin = mover.skin.get();
				check(own(mover.world.system->createAnimator(skeleton, &skin, 1)).get() == nullptr, "the skin of another skeleton was accepted");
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
				std::vector<uint32_t> parents;
				std::vector<BoneTransform> rest;
				std::vector<mat4p> inverseBind;
				for (size_t i = 0; i < BONE_COUNT; ++i)
				{
					parents.push_back(i == 0 ? INVALID_BONE : uint32_t(i - 1 - random.index(glm::min(i, size_t(4)))));
					rest.push_back(makeTransform(random.vector(-0.2f, 0.2f), random.rotation()));
					inverseBind.push_back(glm::translate(mat4p(1.f), random.vector(-1.f, 1.f)));
				}
				skeleton = makeSkeleton(parents, rest);
				skin = makeSkin(skeleton, inverseBind.data());

				std::vector<vec3p> positions;
				std::vector<SkinnedVertex> vertices;
				for (size_t i = 0; i < BONE_COUNT * 4; ++i)
				{
					positions.push_back(random.vector(-1.f, 1.f));
					vertices.push_back({ { uint16_t(i % BONE_COUNT), 0, 0, 0 }, { 65535, 0, 0, 0 } });
				}
				skin->addGeometry(positions.data(), vertices[0].joints, 4, positions.size());

				for (int i = 0; i < 6; ++i)
				{
					float duration = random.range(0.7f, 3.f);
					std::vector<float> times;
					for (float time = 0.f; time < duration; time += 1.f / 30.f) times.push_back(time);
					ClipBuilder builder;
					for (uint32_t bone = 0; bone < BONE_COUNT; ++bone)
					{
						std::vector<float> rotations, translations;
						for (size_t k = 0; k < times.size(); ++k)
						{
							append(rotations, random.rotation());
							append(translations, random.vector(-1.f, 1.f));
						}
						builder.add(bone, ChannelPath::ROTATION, ChannelInterpolation::LINEAR, times, rotations);
						if (bone == 0) builder.add(bone, ChannelPath::TRANSLATION, ChannelInterpolation::LINEAR, times, translations);
					}
					clips.push_back(builder.create(skeleton, duration));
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

			//all matrices, also those of poses that didn't change
			std::vector<mat3x4p> update(float seconds)
			{
				collect(world.update(seconds));
				return m_matrices;
			}

			std::vector<mat3x4p> evaluate(double time)
			{
				world.system->setPlaying(false);
				world.system->setTime(time);
				collect(world.update(0.f));
				return m_matrices;
			}

			World world;
			RCObjectPtr<Skeleton> skeleton;
			RCObjectPtr<Skin> skin;
			std::vector<RCObjectPtr<AnimationClip>> clips;
			std::vector<RCObjectPtr<Animator>> animators;
			std::vector<AABB> bounds;

		private:
			void collect(const AnimationUpdateResult& result)
			{
				m_matrices.resize(animators.size() * BONE_COUNT);
				bounds.resize(animators.size());
				for (size_t i = 0; i < result.poseCount; ++i)
				{
					const PoseUpdate& pose = result.poses[i];
					std::copy(pose.jointMatrices, pose.jointMatrices + pose.jointCount, m_matrices.begin() + pose.pose * BONE_COUNT);
					bounds[pose.pose] = pose.bounds;
				}
			}

			std::vector<mat3x4p> m_matrices;
		};

		void testThreads()
		{
			constexpr size_t POSE_COUNT = 1000;
			Crowd one(1, 3, POSE_COUNT);
			Crowd eight(8, 3, POSE_COUNT);
			for (int frame = 0; frame < 20; ++frame)
			{
				std::vector<mat3x4p> expected = one.update(0.0171f);
				std::vector<mat3x4p> matrices = eight.update(0.0171f);
				if (!areIdentical(expected, matrices)) fail("frame %d: the matrices differ", frame);
				for (size_t i = 0; i < POSE_COUNT; ++i)
				{
					if (one.bounds[i].min != eight.bounds[i].min || one.bounds[i].max != eight.bounds[i].max) fail("frame %d: the bounds of pose %zu differ", frame, i);
				}
			}
		}

		void measure()
		{
			constexpr size_t POSE_COUNT = 1000;
			constexpr int FRAME_COUNT = 300;
			for (size_t threadCount : { 1, 8 })
			{
				Crowd crowd(threadCount, 4, POSE_COUNT);
				crowd.world.update(0.f);
				std::vector<double> times; //per pose, clips that have ended are not evaluated anymore
				for (int frame = 0; frame < FRAME_COUNT; ++frame)
				{
					auto start = std::chrono::steady_clock::now();
					size_t poseCount = crowd.world.update(0.0171f).poseCount;
					times.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / double(poseCount));
				}
				std::sort(times.begin(), times.end());
				double median = times[times.size() / 2];
				printf("    %zu thread%s: %.2f us per pose of %zu bones, %.2f ms for 1000 poses\n", threadCount, threadCount == 1 ? "" : "s", median, Crowd::BONE_COUNT, median);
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
