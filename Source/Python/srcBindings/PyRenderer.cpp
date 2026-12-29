#include <PyRenderer.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererConfiguration.h>
#include <Common/Vector.h>
#include <pybind11/stl.h>
#include <assert.h>
#include <PyRendererCache.h>
#include <PyTexture.h>
#include <PyBuffer.h>
#include <PyMaterial.h>
#include <PyReadback.h>
#include <PyMeshlet.h>
#include <PyPoseSlot.h>
#include <PyRenderPipeline.h>
#include <stdexcept>

namespace YAPT
{

	/////////////////////// PyRenderer ///////////////////////

	DEFINE_BINDING_CLASS(PyRenderer);

	PyRenderer::PyRenderer()
		:m_renderer(nullptr)
	{
	}
	PyRenderer::~PyRenderer()
	{

	}

	bool PyRenderer::init(PyRendererCache* cache, uintptr_t windowHandle, bool enableGPUTrace, const std::string& backend)
	{
		if (m_renderer)
		{
			shutdown();
		}

		RendererInitializeConfig config;
		if (backend == "DirectX12")
		{
			config.graphicsBackend = GraphicsBackend::DirectX12;
		}
		else if (backend == "Vulkan")
		{
			config.graphicsBackend = GraphicsBackend::Vulkan;
		}
		else
		{
			throw pybind11::value_error("unknown graphics backend '" + backend + "', expected DirectX12 or Vulkan");
		}
		config.cache = cache->getRendererCache();
		config.renderSurfaceHandle = (YaptRenderSurfaceHandle)windowHandle;
		config.enableGPUDebugCapture = enableGPUTrace;

		m_renderer = YAPT::createRenderer();
		if (!m_renderer->initialize(config))
		{
			YAPT::destroyRenderer(m_renderer);
			m_renderer = nullptr;
			return false;
		}
		return true;
	}
	void PyRenderer::shutdown()
	{
		if (m_renderer)
		{
			YAPT::destroyRenderer(m_renderer);
			m_renderer = nullptr;
		}
	}



	PyRendererVar PyRenderer::getRendererVariable(const char* varName)
	{
		assert(m_renderer != nullptr);
		return PyRendererVar(m_renderer->getRendererConfiguration()->getRendererVariable(varName));
	}

	std::vector<const char*> PyRenderer::getAllRendererVariableNames()
	{
		assert(m_renderer != nullptr);
		size_t rendererVarsCount = m_renderer->getRendererConfiguration()->getNumberOfRendererVariables();
		std::vector<const char*> rendererVars;
		rendererVars.resize(rendererVarsCount);
		m_renderer->getRendererConfiguration()->queryRendererVariableNamesList(rendererVars.data(), rendererVarsCount);
		return rendererVars;
	}

	static PyRendererVar checkedVariable(RendererVariable* var, const char* name)
	{
		if (var == nullptr)
		{
			throw std::runtime_error(std::string("renderer variable ") + name + " is already registered with a different type, component count or option count");
		}
		return PyRendererVar(var);
	}

	static void checkComponents(size_t defaults, size_t min, size_t max, const char* name)
	{
		if (defaults == 0 || defaults > 4 || defaults != min || defaults != max)
		{
			throw std::runtime_error(std::string("renderer variable ") + name + " needs 1-4 components, the same number for the default, min and max");
		}
	}

	PyRendererVar PyRenderer::registerOptionsVariable(const char* name, uint32_t defaultOption, const std::vector<std::string>& options)
	{
		assert(m_renderer != nullptr);
		Vector<const char*> optionPtrs;
		for (const std::string& option : options)
		{
			optionPtrs.push_back(option.c_str());
		}
		return checkedVariable(m_renderer->registerOptionsVariable(name, defaultOption, optionPtrs.data(), optionPtrs.size()), name);
	}

	PyRendererVar PyRenderer::registerFloatVariable(const char* name, const std::vector<float>& defaultValue, const std::vector<float>& min, const std::vector<float>& max)
	{
		assert(m_renderer != nullptr);
		checkComponents(defaultValue.size(), min.size(), max.size(), name);
		return checkedVariable(m_renderer->registerFloatVariable(name, (uint32_t)defaultValue.size(), defaultValue.data(), min.data(), max.data()), name);
	}

	PyRendererVar PyRenderer::registerIntVariable(const char* name, const std::vector<int32_t>& defaultValue, const std::vector<int32_t>& min, const std::vector<int32_t>& max)
	{
		assert(m_renderer != nullptr);
		checkComponents(defaultValue.size(), min.size(), max.size(), name);
		return checkedVariable(m_renderer->registerIntVariable(name, (uint32_t)defaultValue.size(), defaultValue.data(), min.data(), max.data()), name);
	}

	std::vector<const char*> PyRenderer::getRegisteredRenderPipelineTypes()
	{
		assert(m_renderer != nullptr);
		std::vector<const char*> names(m_renderer->getRegisteredRenderPipelineTypeCount());
		for (size_t i = 0; i < names.size(); ++i)
		{
			names[i] = m_renderer->getRegisteredRenderPipelineTypeName(i);
		}
		return names;
	}

	std::vector<const char*> PyRenderer::getRenderPipelineVariables(const std::string& typeName)
	{
		assert(m_renderer != nullptr);
		for (size_t type = 0; type < m_renderer->getRegisteredRenderPipelineTypeCount(); ++type)
		{
			if (typeName == m_renderer->getRegisteredRenderPipelineTypeName(type))
			{
				std::vector<const char*> variables(m_renderer->getRenderPipelineVariableCount(type));
				for (size_t i = 0; i < variables.size(); ++i)
				{
					variables[i] = m_renderer->getRenderPipelineVariable(type, i);
				}
				return variables;
			}
		}
		throw std::runtime_error("unknown render pipeline type " + typeName);
	}

	std::shared_ptr<PyRenderPipeline> PyRenderer::createRenderPipeline(const char* typeName)
	{
		assert(m_renderer != nullptr);
		RCPtr<RenderPipeline> pipeline = m_renderer->createRenderPipeline(typeName);
		if (!pipeline.get())
		{
			return nullptr;
		}
		return std::make_shared<PyRenderPipeline>(pipeline, typeName);
	}

	void PyRenderer::queueRenderPipeline(const std::shared_ptr<PyRenderPipeline>& pipeline, int32_t order, bool isOutput)
	{
		assert(m_renderer != nullptr);
		if (!pipeline) return;
		RenderPipelineQueueParams params;
		params.order = order;
		params.isOutput = isOutput;
		m_renderer->queueRenderPipeline(pipeline->getPipeline(), params);
	}

	void PyRenderer::setRenderOutputToSurface(size_t width, size_t height, uintptr_t windowHandle)
	{
		WindowSurfaceDefinition def;
		def.width = width;
		def.height = height;
		def.windowHandle = (YaptRenderSurfaceHandle)windowHandle;
		m_renderer->setRenderOutputToSurface(def);
	}
	void PyRenderer::resetRenderOutput()
	{
		m_renderer->resetRenderOutput();
	}


	PyTexture* PyRenderer::createTexture(const char* name, ResourceDimension dimensions, ResourceFormat format, ResourceUsage resourceUsage, uint32_t width, uint32_t height, uint32_t mips, uint32_t depthOrSlices)
	{
		Texture* tex = m_renderer->createTexture(name, dimensions, format, resourceUsage, width, height, mips, depthOrSlices);
		if (tex == nullptr)
		{
			throw std::runtime_error("creating the texture failed, see the log");
		}
		if (name != nullptr)
		{
			tex->setName(name);
		}
		PyTexture* pytex =  new PyTexture(tex);
		tex->Release();
		return pytex;
	}
	PyBuffer* PyRenderer::createBuffer(const char* name, ResourceUsage resourceUsage, size_t size)
	{
		Buffer* buff = m_renderer->createBuffer(name, resourceUsage, size);
		if (buff == nullptr)
		{
			throw std::runtime_error("creating the buffer failed, see the log");
		}
		if (name != nullptr)
		{
			buff->setName(name);
		}
		PyBuffer* pybuf =  new PyBuffer(buff);
		buff->Release();
		return pybuf;
	}

	std::shared_ptr<PyMaterial> PyRenderer::createMaterial(const char* name)
	{
		return std::make_shared<PyMaterial>(m_renderer, name);
	}
	std::shared_ptr<PyMesh> PyRenderer::createMesh(const char* name, const std::vector<PyVertexBufferLayout>& layouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices)
	{
		return std::make_shared<PyMesh>(m_renderer, name,  layouts, vertexCount, submeshCount, use16BitIndices);
	}

	std::shared_ptr<PyPoseSlot> PyRenderer::createPoseSlot(const std::vector<std::shared_ptr<PyMesh>>& meshes, size_t jointCount)
	{
		assert(m_renderer != nullptr);
		Vector<Mesh*> nativeMeshes;
		for (const std::shared_ptr<PyMesh>& mesh : meshes)
		{
			if (!mesh)
			{
				throw pybind11::value_error("a mesh of the pose slot is None");
			}
			nativeMeshes.push_back(mesh->getMesh());
		}
		PoseSlot* slot = m_renderer->createPoseSlot(nativeMeshes.data(), nativeMeshes.size(), jointCount);
		if (slot == nullptr)
		{
			throw std::runtime_error("creating the pose slot failed, see the log");
		}
		auto pySlot = std::make_shared<PyPoseSlot>(slot, meshes);
		slot->Release();
		return pySlot;
	}

	std::shared_ptr<PyReadbackObject> PyRenderer::readback(ReadbackTarget target)
	{
		assert(m_renderer != nullptr);
		ReadbackHandle readback = m_renderer->readback(target);
		return std::make_shared<PyReadbackObject>(readback.get());
	}

	namespace
	{
		MeshletBuildInput makeMeshletBuildInput(uintptr_t indices, size_t indexCount, bool use16BitIndices, uintptr_t positions, size_t positionStrideInBytes, size_t vertexCount, ResourceFormat positionFormat)
		{
			MeshletBuildInput input;
			input.indices = reinterpret_cast<const void*>(indices);
			input.indexCount = indexCount;
			input.use16BitIndices = use16BitIndices;
			input.positions = reinterpret_cast<const void*>(positions);
			input.positionStrideInBytes = positionStrideInBytes;
			input.vertexCount = vertexCount;
			input.positionFormat = positionFormat;
			return input;
		}

		void releasePythonObject(void* userData)
		{
			pybind11::gil_scoped_acquire gil;
			pybind11::handle(static_cast<PyObject*>(userData)).dec_ref();
		}
	}

	std::shared_ptr<PyMeshletBuildResult> PyRenderer::buildMeshlets(uintptr_t indices, size_t indexCount, bool use16BitIndices, uintptr_t positions, size_t positionStrideInBytes, size_t vertexCount, ResourceFormat positionFormat)
	{
		assert(m_renderer != nullptr);
		const MeshletBuildInput input = makeMeshletBuildInput(indices, indexCount, use16BitIndices, positions, positionStrideInBytes, vertexCount, positionFormat);
		MeshletBuildResult* result = nullptr;
		{
			pybind11::gil_scoped_release noGil;
			result = m_renderer->buildMeshlets(input);
		}
		if (!result)
		{
			return nullptr;
		}
		auto pyResult = std::make_shared<PyMeshletBuildResult>(result);
		result->Release();
		return pyResult;
	}

	void PyRenderer::buildMeshletsAsync(std::shared_ptr<PyMesh> mesh, size_t submeshIndex, size_t indexOffset, size_t vertexOffset, PyBuffer* indexBuffer, size_t indexBufferOffsetInBytes,
		uintptr_t indices, size_t indexCount, bool use16BitIndices, uintptr_t positions, size_t positionStrideInBytes, size_t vertexCount, ResourceFormat positionFormat, pybind11::object keepAlive)
	{
		assert(m_renderer != nullptr);
		MeshletAsyncBuildRequest request;
		request.mesh = mesh->getMesh();
		request.submeshIndex = submeshIndex;
		request.indexOffset = indexOffset;
		request.vertexOffset = vertexOffset;
		request.indexBuffer = indexBuffer->getBuffer().get();
		request.indexBufferOffsetInBytes = indexBufferOffsetInBytes;
		request.input = makeMeshletBuildInput(indices, indexCount, use16BitIndices, positions, positionStrideInBytes, vertexCount, positionFormat);
		if (!keepAlive.is_none())
		{
			request.releaseData = &releasePythonObject;
			request.userData = keepAlive.release().ptr();
		}
		m_renderer->buildMeshletsAsync(request);
	}

	bool PyRenderer::hasPendingMeshletBuilds() const
	{
		return m_renderer && m_renderer->hasPendingMeshletBuilds();
	}

	BINDING_FUNC(PyRenderer, m)
	{
		pybind11::class_<PyRenderer>(m, "Renderer")
			.def(pybind11::init<>())
			.def("init", &PyRenderer::init, pybind11::arg("cache"), pybind11::arg("window_handle"), pybind11::arg("enable_gpu_trace"), pybind11::arg("backend") = "DirectX12")
			.def("shutdown", &PyRenderer::shutdown)
			.def("getRendererVariable", &PyRenderer::getRendererVariable)
			.def("getAllRendererVariableNames", &PyRenderer::getAllRendererVariableNames)
			.def("registerOptionsVariable", &PyRenderer::registerOptionsVariable, pybind11::arg("name"), pybind11::arg("default_option"), pybind11::arg("options"))
			.def("registerFloatVariable", &PyRenderer::registerFloatVariable, pybind11::arg("name"), pybind11::arg("default"), pybind11::arg("min"), pybind11::arg("max"))
			.def("registerIntVariable", &PyRenderer::registerIntVariable, pybind11::arg("name"), pybind11::arg("default"), pybind11::arg("min"), pybind11::arg("max"))
			.def("getRegisteredRenderPipelineTypes", &PyRenderer::getRegisteredRenderPipelineTypes)
			.def("getRenderPipelineVariables", &PyRenderer::getRenderPipelineVariables, pybind11::arg("type_name"))
			.def("createRenderPipeline", &PyRenderer::createRenderPipeline)
			.def("queueRenderPipeline", &PyRenderer::queueRenderPipeline, pybind11::arg("pipeline"), pybind11::arg("order") = 0, pybind11::arg("is_output") = false)
			.def("setRenderOutputToSurface", &PyRenderer::setRenderOutputToSurface)
			.def("resetRenderOutput", &PyRenderer::resetRenderOutput)
			.def("createTexture", &PyRenderer::createTexture)
			.def("createBuffer", &PyRenderer::createBuffer)
			.def("createMesh", &PyRenderer::createMesh)
			.def("createMaterial", &PyRenderer::createMaterial)
			.def("createPoseSlot", &PyRenderer::createPoseSlot, pybind11::arg("meshes"), pybind11::arg("joint_count"))
			.def("readback", &PyRenderer::readback)
			.def("buildMeshlets", &PyRenderer::buildMeshlets,
				pybind11::arg("indices"), pybind11::arg("index_count"), pybind11::arg("use_16bit_indices"),
				pybind11::arg("positions"), pybind11::arg("position_stride"), pybind11::arg("vertex_count"), pybind11::arg("position_format"))
			.def("buildMeshletsAsync", &PyRenderer::buildMeshletsAsync,
				pybind11::arg("mesh"), pybind11::arg("submesh_index"), pybind11::arg("index_offset"), pybind11::arg("vertex_offset"),
				pybind11::arg("index_buffer"), pybind11::arg("index_buffer_offset"),
				pybind11::arg("indices"), pybind11::arg("index_count"), pybind11::arg("use_16bit_indices"),
				pybind11::arg("positions"), pybind11::arg("position_stride"), pybind11::arg("vertex_count"), pybind11::arg("position_format"),
				pybind11::arg("keep_alive") = pybind11::none())
			.def("hasPendingMeshletBuilds", &PyRenderer::hasPendingMeshletBuilds);
	
	}
}
