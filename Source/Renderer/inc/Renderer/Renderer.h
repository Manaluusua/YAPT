#pragma once
#include"CommonDefines.h"
#include <Gfx/WindowSurfaceDefinition.h>
#include <Renderer/Material.h>
#include <Renderer/Mesh.h>
#include <Renderer/Meshlet.h>
#include <Math/Math.h>
#include <Renderer/RenderObject.h>
#include <Renderer/Light.h>
#include <Renderer/PoseSlot.h>
#include <Renderer/RendererConfiguration.h>
#include <Renderer/RendererCacheProvider.h>
#include <Renderer/ReadbackHandle.h>
#include <Renderer/RenderPipeline.h>
#include <Common/RCObjectPtr.h>

namespace YAPT
{
	class Renderer;
	RENDERER_MODULE_INTERFACE Renderer* createRenderer();
	RENDERER_MODULE_INTERFACE void destroyRenderer(Renderer* renderer);


	
	enum class GraphicsBackend : uint32_t
	{
		DirectX12,	//GfxDx12.dll
		Vulkan		//GfxVk.dll
	};

	struct RendererInitializeConfig
	{
		RendererCacheProvider* cache = nullptr;
		YaptRenderSurfaceHandle renderSurfaceHandle;
		bool enableGPUDebugCapture;
		GraphicsBackend graphicsBackend = GraphicsBackend::DirectX12;
	};

	struct RenderParameters
	{
		mat4 view;
		mat4 projection;
		vec2 nearFar;
		float frameDeltaInSeconds;

	};

	

	
	class Renderer
	{
	public:

		virtual bool initialize(const RendererInitializeConfig& config) = 0;

		virtual bool setRenderOutputToSurface(const WindowSurfaceDefinition& windowSurface) = 0;
		virtual void resetRenderOutput() = 0;

		//prepare and render are sync points: while one of them runs, no other thread may create, change, upload to or release
		//anything that belongs to the renderer (dropping the last reference is a release), or request a readback.
		//In between, buffers, textures, meshes and materials can be created and changed on any thread, one thread per object.
		//Render objects, variables and the creation of lights and pose slots are limited to the thread that calls render.
		//Debug builds assert this.
		virtual void prepare() = 0;
		virtual void render(const RenderParameters& renderParams) = 0;

		//createTexture and createBuffer return nullptr when all descriptors are in use
		virtual Texture* createTexture(const char* name, ResourceDimension dimensions, ResourceFormat format, ResourceUsage resourceUsage, uint32_t width, uint32_t height, uint32_t mips = 1, uint32_t depthOrSlices = 1) = 0;
		virtual Buffer* createBuffer(const char* name, ResourceUsage resourceUsage, size_t size) = 0;

		virtual ReadbackHandle readback(ReadbackTarget target) = 0;

		/**
			Creates a mesh with given layouts. Buffers bound to the mesh are assumed to be in the same order (ie. buffer bound to index 0 has the layout of the first layout in the list passed here).
		*/
		virtual Mesh* createMesh(const VertexBufferLayout* layouts, size_t numberOfVertexBufferLayouts, size_t vertexCount, size_t submeshCount, bool use16BitIndices) = 0;
		virtual Material* createMaterial() = 0;
		virtual RenderObject* createRenderObject() = 0;
		virtual Light* createLight(LightType type) = 0;
		/**
			A pose of meshes that are skinned by the same joint matrices. Every mesh needs its joints and weights interleaved in a vertex buffer of their own:
			JOINTS 0 (RGBA16_UINT, offset 0) and WEIGHTS 0 (RGBA16_UNORM, offset 8), and for up to eight influences also JOINTS 1 (offset 16) and WEIGHTS 1 (offset 24).
			The weights of a vertex have to add up to 65535. Returns nullptr and logs an error for other meshes.
		*/
		virtual PoseSlot* createPoseSlot(Mesh* const* meshes, size_t meshCount, size_t jointCount) = 0;

		// Builds meshlets on the calling thread, using the renderer cache. Returns nullptr for invalid input. The caller owns one reference.
		virtual MeshletBuildResult* buildMeshlets(const MeshletBuildInput& input) = 0;
		virtual void buildMeshletsAsync(const MeshletAsyncBuildRequest& request) = 0;
		virtual bool hasPendingMeshletBuilds() const = 0;

		virtual RendererConfiguration* getRendererConfiguration() = 0;

		//register variables only from the thread calling render, an existing name with the same type returns the existing variable, nullptr on a type mismatch
		virtual RendererVariable* registerOptionsVariable(const char* name, uint32_t defaultOption, const char* const* options, size_t optionCount) = 0;
		virtual RendererVariable* registerFloatVariable(const char* name, uint32_t componentCount, const float* defaultValue, const float* min, const float* max) = 0;
		virtual RendererVariable* registerIntVariable(const char* name, uint32_t componentCount, const int32_t* defaultValue, const int32_t* min, const int32_t* max) = 0;

		//pipeline types are registered by name when their module loads, register only from the thread calling render.
		//variables are names or groups ("Denoise" is every "Denoise.*") that only the pipelines declaring them read, undeclared ones are common to all pipelines
		virtual bool registerRenderPipelineType(const char* name, RenderPipelineFactoryFn factory, void* userData, const char* const* variables = nullptr, size_t variableCount = 0) = 0;
		virtual size_t getRegisteredRenderPipelineTypeCount() const = 0;
		virtual const char* getRegisteredRenderPipelineTypeName(size_t index) const = 0;
		virtual size_t getRenderPipelineVariableCount(size_t typeIndex) const = 0;
		virtual const char* getRenderPipelineVariable(size_t typeIndex, size_t index) const = 0;
		//nullptr for unknown names
		virtual RCPtr<RenderPipeline> createRenderPipeline(const char* typeName) = 0;
		//runs the pipeline in the next render call, queue it again for every frame it should run in
		virtual void queueRenderPipeline(RenderPipeline* pipeline, const RenderPipelineQueueParams& params) = 0;

	protected:
		virtual ~Renderer() {};

		RENDERER_MODULE_INTERFACE friend void destroyRenderer(Renderer* renderer);
	};


	
}
