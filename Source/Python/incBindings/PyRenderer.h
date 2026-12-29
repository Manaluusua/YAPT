#pragma once
#include <vector>
#include <string>
#include <PyBindingsCommon.h>
#include <Common/RCObjectPtr.h>
#include <PyRendererVar.h>
#include <Windows.h>
#include <PyMesh.h>
#include <Renderer/ReadbackHandle.h>
namespace YAPT
{
	class Renderer;
	class PyRendererVar;
	class PyRendererCache;
	class ResourceAllocationPool;
	class PyTexture;
	class PyBuffer;
	class PyMaterial;
	class PyPoseSlot;
	class PyReadbackObject;
	class PyMeshletBuildResult;
	class PyRenderPipeline;

	class PyRenderer
	{
	public:
		DECLARE_BINDING_CLASS(PyRenderer);

		PyRenderer();
		~PyRenderer();

		//backend is "DirectX12" or "Vulkan", false when the backend dll or the device fails to load
		bool init(PyRendererCache* cache, uintptr_t windowHandle, bool enableGPUTrace, const std::string& backend);
		void shutdown();
		
		void setRenderOutputToSurface(size_t width, size_t height, uintptr_t windowHandle);
		void resetRenderOutput();

		PyTexture* createTexture(const char* name, ResourceDimension dimensions, ResourceFormat format, ResourceUsage resourceUsage, uint32_t width, uint32_t height, uint32_t mips = 1, uint32_t depthOrSlices = 1);
		PyBuffer* createBuffer(const char* name, ResourceUsage resourceUsage, size_t size);

		std::shared_ptr<PyMaterial> createMaterial(const char* name);
		std::shared_ptr<PyMesh> createMesh(const char* name, const std::vector<PyVertexBufferLayout>& layouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices);

		std::shared_ptr<PyPoseSlot> createPoseSlot(const std::vector<std::shared_ptr<PyMesh>>& meshes, size_t jointCount);

		std::shared_ptr<PyReadbackObject> readback(ReadbackTarget target);

		std::shared_ptr<PyMeshletBuildResult> buildMeshlets(uintptr_t indices, size_t indexCount, bool use16BitIndices, uintptr_t positions, size_t positionStrideInBytes, size_t vertexCount, ResourceFormat positionFormat);
		void buildMeshletsAsync(std::shared_ptr<PyMesh> mesh, size_t submeshIndex, size_t indexOffset, size_t vertexOffset, PyBuffer* indexBuffer, size_t indexBufferOffsetInBytes,
			uintptr_t indices, size_t indexCount, bool use16BitIndices, uintptr_t positions, size_t positionStrideInBytes, size_t vertexCount, ResourceFormat positionFormat, pybind11::object keepAlive);
		bool hasPendingMeshletBuilds() const;

		PyRendererVar getRendererVariable(const char* varName);
		std::vector<const char*> getAllRendererVariableNames();

		PyRendererVar registerOptionsVariable(const char* name, uint32_t defaultOption, const std::vector<std::string>& options);
		PyRendererVar registerFloatVariable(const char* name, const std::vector<float>& defaultValue, const std::vector<float>& min, const std::vector<float>& max);
		PyRendererVar registerIntVariable(const char* name, const std::vector<int32_t>& defaultValue, const std::vector<int32_t>& min, const std::vector<int32_t>& max);

		std::vector<const char*> getRegisteredRenderPipelineTypes();
		std::vector<const char*> getRenderPipelineVariables(const std::string& typeName);
		std::shared_ptr<PyRenderPipeline> createRenderPipeline(const char* typeName);
		void queueRenderPipeline(const std::shared_ptr<PyRenderPipeline>& pipeline, int32_t order, bool isOutput);

		inline Renderer* getRenderer() { return m_renderer; }
	private:
		Renderer* m_renderer;

		
	};
}

