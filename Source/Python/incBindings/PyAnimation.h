#pragma once
#include <PyBindingsCommon.h>
#include <pybind11/numpy.h>
#include <pybind11/stl.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.h>
#include <Animation/Skin.h>
#include <Common/RCObjectPtr.h>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace YAPT
{
	typedef pybind11::array_t<float, pybind11::array::c_style | pybind11::array::forcecast> PyFloatArray;

	class PySkeleton
	{
	public:
		DECLARE_BINDING_CLASS(PySkeleton); //registers the other classes of this header too

		//name, parent (-1 for roots), translation, rotation (x, y, z, w), scale
		typedef std::tuple<std::string, int32_t, std::array<float, 3>, std::array<float, 4>, std::array<float, 3>> Bone;
		static std::shared_ptr<PySkeleton> create(const std::string& name, const std::vector<Bone>& bones);

		size_t getBoneCount() const { return m_skeleton->getBoneCount(); }
		std::vector<std::string> getBoneNames() const;
		Skeleton* getSkeleton() const { return m_skeleton.get(); }

	private:
		RCObjectPtr<Skeleton> m_skeleton;
	};

	class PySkin
	{
	public:
		//the matrices have 16 floats per joint, stored by column as in glTF. None: identity
		static std::shared_ptr<PySkin> create(const PySkeleton& skeleton, const std::vector<uint32_t>& jointBones, const std::optional<PyFloatArray>& inverseBindMatrices);

		//(vertex count, 3) and (vertex count, 8 or 16), see Skin::addGeometry
		void addGeometry(const PyFloatArray& positions, const pybind11::array_t<uint16_t, pybind11::array::c_style>& jointsAndWeights);
		size_t getJointCount() const { return m_skin->getJointCount(); }
		Skin* getSkin() const { return m_skin.get(); }

	private:
		RCObjectPtr<Skin> m_skin;
	};

	class PyAnimationClip
	{
	public:
		//bone, path, interpolation, times, values. See AnimationChannelDefinition
		typedef std::tuple<uint32_t, ChannelPath, ChannelInterpolation, PyFloatArray, PyFloatArray> Channel;
		static std::shared_ptr<PyAnimationClip> create(const std::string& name, const PySkeleton& skeleton, const std::vector<Channel>& channels, float duration);

		const char* getName() const { return m_clip->getName(); }
		float getDuration() const { return m_clip->getDuration(); }
		AnimationClip* getClip() const { return m_clip.get(); }

	private:
		RCObjectPtr<AnimationClip> m_clip;
	};
}
