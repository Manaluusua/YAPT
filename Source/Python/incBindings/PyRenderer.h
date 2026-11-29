#pragma once
#include <vector>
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
	class PyReadbackObject;
	class PyMeshletBuildResult;

	class PyRenderer
	{
	public:
		DECLARE_BINDING_CLASS(PyRenderer);

		PyRenderer();
		~PyRenderer();

		void init(PyRendererCache* cache, uintptr_t windowHandle, bool enableGPUTrace);
		void shutdown();
		
		void setRenderOutputToSurface(size_t width, size_t height, uintptr_t windowHandle);
		void resetRenderOutput();

		PyTexture* createTexture(const char* name, ResourceDimension dimensions, ResourceFormat format, ResourceUsage resourceUsage, uint32_t width, uint32_t height, uint32_t mips = 1, uint32_t depthOrSlices = 1);
		PyBuffer* createBuffer(const char* name, ResourceUsage resourceUsage, size_t size);

		std::shared_ptr<PyMaterial> createMaterial(const char* name);
		std::shared_ptr<PyMesh> createMesh(const char* name, const std::vector<PyVertexBufferLayout>& layouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices);

		std::shared_ptr<PyReadbackObject> readback(ReadbackTarget target);

		std::shared_ptr<PyMeshletBuildResult> buildMeshlets(uintptr_t indices, size_t indexCount, bool use16BitIndices, uintptr_t positions, size_t positionStrideInBytes, size_t vertexCount, ResourceFormat positionFormat);
		void buildMeshletsAsync(std::shared_ptr<PyMesh> mesh, size_t submeshIndex, size_t indexOffset, size_t vertexOffset, PyBuffer* indexBuffer, size_t indexBufferOffsetInBytes,
			uintptr_t indices, size_t indexCount, bool use16BitIndices, uintptr_t positions, size_t positionStrideInBytes, size_t vertexCount, ResourceFormat positionFormat, pybind11::object keepAlive);
		bool hasPendingMeshletBuilds() const;

		PyRendererVar getRendererVariable(const char* varName);
		std::vector<const char*> getAllRendererVariableNames();

		inline Renderer* getRenderer() { return m_renderer; }
	private:
		Renderer* m_renderer;

		
	};
}

