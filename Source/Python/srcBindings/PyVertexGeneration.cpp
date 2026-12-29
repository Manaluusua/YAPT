#include <PyBindingsCommon.h>
#include <Renderer/VertexGeneration.h>
#include <pybind11/numpy.h>
#include <pybind11/stl.h>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace YAPT
{
	class PyVertexGeneration
	{
	public:
		DECLARE_BINDING_CLASS(PyVertexGeneration);
	};

	DEFINE_BINDING_CLASS(PyVertexGeneration)

	namespace
	{
		namespace py = pybind11;

		using FloatArray = py::array_t<float, py::array::c_style | py::array::forcecast>;
		using IndexArray = py::array_t<uint32_t, py::array::c_style | py::array::forcecast>;
		//positions, normals, uvs, indices
		using Primitive = std::tuple<FloatArray, std::optional<FloatArray>, std::optional<FloatArray>, std::optional<IndexArray>>;

		const void* getVertices(const std::optional<FloatArray>& array, py::ssize_t vertexCount, py::ssize_t components)
		{
			if (!array)
			{
				return nullptr;
			}
			if (array->ndim() != 2 || array->shape(0) != vertexCount || array->shape(1) != components)
			{
				throw py::value_error("positions and normals need a row of three values per vertex, uvs one of two");
			}
			return array->data();
		}

		//the array takes over the memory
		template<typename Scalar, typename T>
		py::object makeArray(Vector<T>& values)
		{
			if (values.empty())
			{
				return py::none();
			}
			auto* storage = new Vector<T>(std::move(values));
			py::capsule owner(storage, [](void* data) { delete static_cast<Vector<T>*>(data); });
			std::vector<py::ssize_t> shape = { py::ssize_t(storage->size()) };
			if (sizeof(T) != sizeof(Scalar))
			{
				shape.push_back(py::ssize_t(sizeof(T) / sizeof(Scalar)));
			}
			return py::array_t<Scalar>(shape, reinterpret_cast<const Scalar*>(storage->data()), owner);
		}

		py::list generate(const std::vector<Primitive>& primitives, size_t threadCount)
		{
			Vector<VertexGenerationInput> inputs(primitives.size());
			for (size_t i = 0; i < primitives.size(); ++i)
			{
				const auto& [positions, normals, uvs, indices] = primitives[i];
				VertexGenerationInput& input = inputs[i];
				input.vertexCount = positions.ndim() > 0 ? size_t(positions.shape(0)) : 0;
				input.positions = getVertices(positions, py::ssize_t(input.vertexCount), 3);
				input.normals = getVertices(normals, py::ssize_t(input.vertexCount), 3);
				input.uvs = getVertices(uvs, py::ssize_t(input.vertexCount), 2);
				if (input.normals != nullptr && input.uvs == nullptr)
				{
					throw py::value_error("there is nothing to generate for a primitive with normals and without uvs");
				}
				if (indices)
				{
					input.indices = indices->data();
					input.indexCount = size_t(indices->size());
				}
			}

			Vector<GeneratedVertices> results(inputs.size());
			bool succeeded = false;
			{
				py::gil_scoped_release noGil;
				succeeded = generateVertexAttributes(inputs.data(), results.data(), inputs.size(), threadCount);
			}
			if (!succeeded)
			{
				throw py::value_error("generating normals and tangents failed, see the log");
			}

			py::list lists;
			for (GeneratedVertices& result : results)
			{
				lists.append(py::make_tuple(makeArray<uint32_t>(result.sourceVertices), makeArray<uint32_t>(result.indices),
					makeArray<float>(result.normals), makeArray<float>(result.tangents)));
			}
			return lists;
		}
	}

	BINDING_FUNC(PyVertexGeneration, m)
	{
		m.def("generateVertexAttributes", &generate, py::arg("primitives"), py::arg("thread_count") = 0,
			"Takes (positions, normals or None, uvs or None, indices or None) per primitive and returns (source vertices, indices, normals or None, tangents or None), see Renderer/VertexGeneration.h");
	}
}
