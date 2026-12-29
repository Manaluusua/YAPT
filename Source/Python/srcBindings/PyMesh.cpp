#include <PyMesh.h>
#include <Renderer/Mesh.h>
#include <Renderer/Renderer.h>
#include <Common/Vector.h>
#include <pybind11/stl.h>
#include <PyBuffer.h>
#include <PyMeshlet.h>

namespace YAPT
{
	DEFINE_BINDING_CLASS(PyMesh);
	PyMesh::PyMesh(Renderer* rend, const char* name, const std::vector<PyVertexBufferLayout>& layouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices)
		:m_name(name)
	{
		Vector<VertexBufferLayout> layoutsNative;
		Vector<Attribute> attributesNative;

		size_t attributeCount = 0;
		for (size_t i = 0; i < layouts.size(); ++i)
		{
			attributeCount += layouts[i].attributes.size();
		}
		
		layoutsNative.reserve(layouts.size());
		attributesNative.reserve(attributeCount);
		
		for (size_t i = 0; i < layouts.size(); ++i)
		{
			VertexBufferLayout dl;
			const PyVertexBufferLayout& sl = layouts[i];
			dl.attributeCount = (uint32_t)sl.attributes.size();
			dl.attributes = attributesNative.data() + attributesNative.size();
			dl.vertexStrideInBytes = sl.vertexStrideInBytes;

			for (size_t k = 0; k < sl.attributes.size(); ++k)
			{
				Attribute attrib;
				attrib.format = sl.attributes[k].format;
				attrib.semantic = AttributeSemantic(sl.attributes[k].semanticName, sl.attributes[k].semanticIndex);
				attrib.offset = sl.attributes[k].offset;
				attributesNative.push_back(attrib);
			}
			layoutsNative.push_back(dl);

		}

		m_mesh = rend->createMesh(layoutsNative.data(), layoutsNative.size(), vertexCount, submeshCount, use16BitIndices);
		m_mesh.get()->Release();

	}
	PyMesh::~PyMesh()
	{
		m_mesh = nullptr;
	}

	const char* PyMesh::getName() const
	{
		return m_name.c_str();
	}

	std::tuple<vec3p, vec3p> PyMesh::calculateBoundsFromVertexBuffer(uintptr_t vertexData, uintptr_t indexData, size_t indexOffset, size_t indexCount, size_t vertexOffset, size_t vertexStride, bool use16BitIndices)
	{
		char* vertexDataPtr = reinterpret_cast<char*>(vertexData);
		char* indexDataPtr = reinterpret_cast<char*>(indexData);

		
		vec3p p;
		AABB bounds = AABB::createEmpty();

		int32_t indexSizeInBytes = use16BitIndices ? 2 : 4;

		for (size_t i = 0; i < indexCount; ++i)
		{
			uint32_t index = 0;
			memcpy(&index, indexDataPtr + (i + indexOffset) * indexSizeInBytes, indexSizeInBytes);
			memcpy(&p, vertexDataPtr + (index + vertexOffset) * vertexStride, sizeof(vec3p));
			bounds.encapsulate(p);

		}
		return std::make_tuple(bounds.min, bounds.max);
	}

	void PyMesh::setVertexBuffer(size_t bufferIndex, PyBuffer* buffer, size_t offsetInBytes)
	{
		m_mesh->setVertexBuffer(bufferIndex, buffer->getBuffer().get(), offsetInBytes);
	}
	void PyMesh::setIndexBuffer(PyBuffer* buffer, size_t offsetInBytes)
	{
		m_mesh->setIndexBuffer(buffer->getBuffer().get(), offsetInBytes);
	}

	size_t PyMesh::getSubmeshCount() const
	{
		return m_mesh->getSubmeshCount();
	}

	void PyMesh::setSubmesh(size_t submeshIndex, size_t indexOffset, size_t indexCount, size_t vertexOffset, const vec3p& min, const vec3p& max)
	{
		SubmeshDefinition smRange;
		smRange.indexOffset = indexOffset;
		smRange.indexCount = indexCount;
		smRange.vertexOffset = vertexOffset;
		smRange.bounds.min = min;
		smRange.bounds.max = max;
		m_mesh->setSubmesh(submeshIndex, smRange);
	}

	void PyMesh::setSubmeshWithMeshlets(size_t submeshIndex, size_t indexOffset, size_t indexCount, size_t vertexOffset, const PyMeshletBuildResult& meshlets)
	{
		const MeshletBuildResult* result = meshlets.getResult();
		SubmeshDefinition smRange;
		smRange.indexOffset = indexOffset;
		smRange.indexCount = indexCount;
		smRange.vertexOffset = vertexOffset;
		smRange.bounds = AABB(vec3(result->getBoundsMin()), vec3(result->getBoundsMax()));
		smRange.meshlets = result->getMeshlets();
		smRange.meshletCount = result->getMeshletCount();
		m_mesh->setSubmesh(submeshIndex, smRange);
	}

	BINDING_FUNC(PyMesh, m)
	{
		pybind11::class_<PyMeshAttribute>(m, "MeshAttribute")
			.def(pybind11::init<>())  // Default constructor
			.def(pybind11::init<ResourceFormat, AttributeSemanticName, int>())
			.def(pybind11::init<ResourceFormat, AttributeSemanticName, int, int>())
			.def_readwrite("format", &PyMeshAttribute::format)
			.def_readwrite("semanticName", &PyMeshAttribute::semanticName)
			.def_readwrite("semanticIndex", &PyMeshAttribute::semanticIndex);

		pybind11::class_<PyVertexBufferLayout>(m, "VertexBufferLayout")
			.def(pybind11::init<>())  // Default constructor
			.def(pybind11::init<const std::vector<PyMeshAttribute>&, uint32_t>())
			.def_readwrite("attributes", &PyVertexBufferLayout::attributes)
			.def_readwrite("vertexStrideInBytes", &PyVertexBufferLayout::vertexStrideInBytes)
			.def_readonly_static("STRIDE_TIGHTLY_PACKED", &PyVertexBufferLayout::STRIDE_TIGHTLY_PACKED);


		pybind11::class_<PyMesh, std::shared_ptr<PyMesh>>(m, "Mesh")
			.def("getName", &PyMesh::getName)
			.def("setVertexBuffer", &PyMesh::setVertexBuffer)
			.def("setIndexBuffer", &PyMesh::setIndexBuffer)
			.def("setSubmesh", &PyMesh::setSubmesh)
			.def("setSubmeshWithMeshlets", &PyMesh::setSubmeshWithMeshlets)
			.def("getSubmeshCount", &PyMesh::getSubmeshCount)
			.def_static("calculateBoundsFromVertexBuffer", &PyMesh::calculateBoundsFromVertexBuffer);

		
	}
}