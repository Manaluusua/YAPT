#include <PyAnimation.h>
#include <Animation/Retargeting.h>
#include <Common/Vector.h>
#include <Math/Math.h>
#include <set>
#include <stdio.h>

namespace YAPT
{
	namespace
	{
		//takes over the reference that the create functions return
		template<typename PyType, typename T>
		std::shared_ptr<PyType> wrap(T* object, RCObjectPtr<T> PyType::* member, const std::string& description)
		{
			if (object == nullptr)
			{
				throw pybind11::value_error("couldn't create " + description + ", the log has the reason");
			}
			std::shared_ptr<PyType> wrapper = std::make_shared<PyType>();
			(*wrapper).*member = object;
			object->Release();
			return wrapper;
		}
	}

	DEFINE_BINDING_CLASS(PySkeleton);

	std::shared_ptr<PySkeleton> PySkeleton::create(const std::string& name, const std::vector<Bone>& bones)
	{
		Vector<BoneDefinition> definitions;
		definitions.reserve(bones.size());
		for (const Bone& bone : bones)
		{
			const auto& [boneName, parent, translation, rotation, scale] = bone;
			BoneDefinition definition;
			definition.name = boneName.c_str();
			definition.parent = parent < 0 ? INVALID_BONE : uint32_t(parent);
			definition.rest.translation = vec3p(translation[0], translation[1], translation[2]);
			definition.rest.rotation = quatp(rotation[3], rotation[0], rotation[1], rotation[2]);
			definition.rest.scale = vec3p(scale[0], scale[1], scale[2]);
			definitions.push_back(definition);
		}
		return wrap(createSkeleton(name.c_str(), definitions.data(), definitions.size()), &PySkeleton::m_skeleton, "skeleton " + name);
	}

	std::shared_ptr<PySkeleton> PySkeleton::wrapSkeleton(Skeleton* skeleton)
	{
		std::shared_ptr<PySkeleton> wrapper = std::make_shared<PySkeleton>();
		wrapper->m_skeleton = skeleton;
		return wrapper;
	}

	std::vector<std::string> PySkeleton::getBoneNames() const
	{
		std::vector<std::string> names;
		for (size_t i = 0; i < m_skeleton->getBoneCount(); ++i)
		{
			names.push_back(m_skeleton->getBoneName(i));
		}
		return names;
	}

	std::shared_ptr<PySkin> PySkin::create(const PySkeleton& skeleton, const std::vector<uint32_t>& jointBones, const std::optional<PyFloatArray>& inverseBindMatrices)
	{
		if (inverseBindMatrices.has_value() && size_t(inverseBindMatrices->size()) != jointBones.size() * 16)
		{
			throw pybind11::value_error("a skin needs one inverse bind matrix per joint");
		}
		const mat4p* matrices = inverseBindMatrices.has_value() ? reinterpret_cast<const mat4p*>(inverseBindMatrices->data()) : nullptr;
		return wrap(createSkin(skeleton.getSkeleton(), jointBones.data(), matrices, jointBones.size()), &PySkin::m_skin, "a skin");
	}

	void PySkin::addGeometry(const PyFloatArray& positions, const pybind11::array_t<uint16_t, pybind11::array::c_style>& jointsAndWeights)
	{
		if (positions.ndim() != 2 || positions.shape(1) != 3 || jointsAndWeights.ndim() != 2 || jointsAndWeights.shape(0) != positions.shape(0) ||
			(jointsAndWeights.shape(1) != 8 && jointsAndWeights.shape(1) != 16))
		{
			throw pybind11::value_error("the positions need the shape (vertex count, 3), the joints and weights (vertex count, 8 or 16)");
		}
		m_skin->addGeometry(reinterpret_cast<const vec3p*>(positions.data()), jointsAndWeights.data(), size_t(jointsAndWeights.shape(1)) / 2, size_t(positions.shape(0)));
	}

	std::shared_ptr<PyAnimationClip> PyAnimationClip::create(const std::string& name, const PySkeleton& skeleton, const std::vector<Channel>& channels, float duration)
	{
		Vector<AnimationChannelDefinition> definitions;
		definitions.reserve(channels.size());
		for (const Channel& channel : channels)
		{
			const auto& [bone, path, interpolation, times, values] = channel;
			AnimationChannelDefinition definition;
			definition.bone = bone;
			definition.path = path;
			definition.interpolation = interpolation;
			definition.times = times.data();
			definition.values = values.data();
			definition.keyCount = size_t(times.size());
			definitions.push_back(definition);

			size_t valuesPerKey = (path == ChannelPath::ROTATION ? 4 : 3) * (interpolation == ChannelInterpolation::CUBIC_SPLINE ? 3 : 1);
			if (size_t(values.size()) != definition.keyCount * valuesPerKey)
			{
				throw pybind11::value_error("clip " + name + ": a channel of bone " + std::to_string(bone) + " needs " + std::to_string(valuesPerKey) + " values per key");
			}
		}
		return wrap(createAnimationClip(name.c_str(), skeleton.getSkeleton(), definitions.data(), definitions.size(), duration), &PyAnimationClip::m_clip, "clip " + name);
	}

	std::shared_ptr<PySkinningGroup> PySkinningGroup::create(AnimationSystem* system, const SkinningGroupSettings& settings)
	{
		return wrap(system->createSkinningGroup(settings), &PySkinningGroup::m_group, "skinning group");
	}

	PyRetargetReport::PyRetargetReport(AnimationSystem* system, Skeleton* sourceSkeleton, Skeleton* targetSkeleton)
		:source(sourceSkeleton->getName()),
		target(targetSkeleton->getName())
	{
		const RetargetReport report = system->getRetargetReport(sourceSkeleton, targetSkeleton);
		id = report.id;
		turn = glm::degrees(report.turn);
		movementScale = report.movementScale;
		if (id == 0) return;

		Vector<bool> isUsed(sourceSkeleton->getBoneCount());
		for (size_t i = 0; i < targetSkeleton->getBoneCount(); ++i)
		{
			const uint32_t match = report.matches[i].sourceBone;
			std::optional<std::string>& name = matches[targetSkeleton->getBoneName(i)];
			if (match != INVALID_BONE)
			{
				name = sourceSkeleton->getBoneName(match);
				isUsed[match] = true;
			}
			else
			{
				bonesWithoutMatch.push_back(targetSkeleton->getBoneName(i));
			}
		}
		for (size_t i = 0; i < isUsed.size(); ++i)
		{
			if (!isUsed[i]) unusedBones.push_back(sourceSkeleton->getBoneName(i));
		}
	}

	std::string PyRetargetReport::toString() const
	{
		if (id == 0) return "clips of " + source + " fit " + target + " as they are";

		const auto list = [](const std::vector<std::string>& names)
		{
			constexpr size_t MAX_NAMES = 12;
			std::string text;
			for (size_t i = 0; i < names.size() && i < MAX_NAMES; ++i) text += (i > 0 ? ", " : "") + names[i];
			return names.empty() ? "none" : names.size() > MAX_NAMES ? text + " and " + std::to_string(names.size() - MAX_NAMES) + " more" : text;
		};
		char numbers[128];
		snprintf(numbers, sizeof(numbers), "%zu of %zu bones have a match, turned by %.1f degrees, movement scaled by %.3f", matches.size() - bonesWithoutMatch.size(), matches.size(), turn, movementScale);
		return "retargeting clips of " + source + " to " + target + ": " + numbers + "\n  bones without a match: " + list(bonesWithoutMatch) + "\n  unused bones of the clips: " + list(unusedBones);
	}

	void PyRetargetReport::printOnce(AnimationSystem* system, Skeleton* source, Skeleton* target)
	{
		static std::set<uint64_t> s_printedReports = { 0 };
		if (s_printedReports.insert(system->getRetargetReport(source, target).id).second)
		{
			pybind11::print(PyRetargetReport(system, source, target).toString());
		}
	}

	BINDING_FUNC(PySkeleton, m)
	{
		pybind11::class_<PySkeleton, std::shared_ptr<PySkeleton>>(m, "Skeleton")
			.def(pybind11::init(&PySkeleton::create), pybind11::arg("name"), pybind11::arg("bones"))
			.def("getName", &PySkeleton::getName)
			.def("getBoneCount", &PySkeleton::getBoneCount)
			.def("getBoneNames", &PySkeleton::getBoneNames);

		pybind11::class_<PySkin, std::shared_ptr<PySkin>>(m, "Skin")
			.def(pybind11::init(&PySkin::create), pybind11::arg("skeleton"), pybind11::arg("joint_bones"), pybind11::arg("inverse_bind_matrices") = pybind11::none())
			.def("addGeometry", &PySkin::addGeometry, pybind11::arg("positions"), pybind11::arg("joints_and_weights"))
			.def("getJointCount", &PySkin::getJointCount);

		pybind11::enum_<ChannelPath>(m, "ChannelPath")
			.value("TRANSLATION", ChannelPath::TRANSLATION)
			.value("ROTATION", ChannelPath::ROTATION)
			.value("SCALE", ChannelPath::SCALE);

		pybind11::enum_<ChannelInterpolation>(m, "ChannelInterpolation")
			.value("STEP", ChannelInterpolation::STEP)
			.value("LINEAR", ChannelInterpolation::LINEAR)
			.value("CUBIC_SPLINE", ChannelInterpolation::CUBIC_SPLINE);

		pybind11::class_<PyAnimationClip, std::shared_ptr<PyAnimationClip>>(m, "AnimationClip")
			.def(pybind11::init(&PyAnimationClip::create), pybind11::arg("name"), pybind11::arg("skeleton"), pybind11::arg("channels"), pybind11::arg("duration"))
			.def("getName", &PyAnimationClip::getName)
			.def("getSkeleton", &PyAnimationClip::getSkeleton)
			.def("getDuration", &PyAnimationClip::getDuration);

		pybind11::class_<PySkinningGroup, std::shared_ptr<PySkinningGroup>>(m, "SkinningGroup")
			.def("getMemberCount", &PySkinningGroup::getMemberCount);

		pybind11::class_<PyRetargetReport>(m, "RetargetReport")
			.def_property_readonly("isRetargeted", [](const PyRetargetReport& report) { return report.id != 0; })
			.def_readonly("matches", &PyRetargetReport::matches)
			.def_readonly("bonesWithoutMatch", &PyRetargetReport::bonesWithoutMatch)
			.def_readonly("unusedBones", &PyRetargetReport::unusedBones)
			.def_readonly("turn", &PyRetargetReport::turn)
			.def_readonly("movementScale", &PyRetargetReport::movementScale)
			.def("__str__", &PyRetargetReport::toString);
	}
}
