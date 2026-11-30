
include("../../CMakeCommon.txt")

list(APPEND CMAKE_MODULE_PATH 
	"${CMAKE_CURRENT_LIST_DIR}/cmake/"
)


project(Renderer)


set(HEADERS
	inc/Renderer/Renderer.h
	inc/Renderer/CommonDefines.h
	inc/Renderer/Mesh.h
	inc/Renderer/Buffer.h
	inc/Renderer/Texture.h
	inc/Renderer/Material.h
	inc/Renderer/RenderObject.h
	inc/Renderer/Light.h
	inc/Renderer/MeshUtility.h
	inc/Renderer/RendererConfiguration.h
	inc/Renderer/RendererCacheProvider.h
	inc/Renderer/ReadbackHandle.h
	inc/Renderer/Meshlet.h
	
	inc/Renderer/Shared/CRendererConfiguration.h
	inc/Renderer/Shared/RenderObjectManager.h
	inc/Renderer/Shared/RenderObjectProxy.h
	
	inc/Renderer/Shared/MeshManager.h
	inc/Renderer/Shared/ChangeVersion.h
	inc/Renderer/Shared/MeshProxy.h
	inc/Renderer/Shared/MeshInternal.h
	
	inc/Renderer/Shared/MaterialManager.h
	inc/Renderer/Shared/MaterialProxy.h
	inc/Renderer/Shared/MaterialInternal.h
	
	inc/Renderer/Shared/BufferImpl.h
	inc/Renderer/Shared/TextureImpl.h
	inc/Renderer/Shared/CRenderer.h
	inc/Renderer/Shared/ReadbackManager.h
	
	inc/Renderer/Shared/BindlessTextureManager.h
	inc/Renderer/Shared/BindlessBufferManager.h
	inc/Renderer/Shared/BindlessMaterialManager.h
	inc/Renderer/Shared/BindlessMeshManager.h
	inc/Renderer/Shared/SceneInstanceData.h
	inc/Renderer/Shared/SceneGpuData.h
	inc/Renderer/Shared/LightManager.h
	inc/Renderer/Shared/LightProxy.h
	
	inc/Renderer/Shared/RendererVariableHandles.h
	inc/Renderer/Shared/RenderView.h
	inc/Renderer/Shared/RendererCache.h

	inc/Renderer/Shared/Meshlets/MeshletBuilder.h
	inc/Renderer/Shared/Meshlets/MeshletBuildService.h

	inc/Renderer/Shared/Utility/RenderUtility.h
	inc/Renderer/Shared/Utility/PipelineStateDescriptionUtility.h
	inc/Renderer/Shared/Utility/CoreRenderResourcesUtility.h
	inc/Renderer/Shared/Utility/RenderResourcesPool.h
	inc/Renderer/Shared/Utility/RenderAPIAbstractionUtility.h
	inc/Renderer/Shared/Utility/ShaderLibrary.h
	inc/Renderer/Shared/Utility/PipelineLayoutHelper.h
	
	inc/Renderer/Shared/Utility/DescriptorSetUtility.h
	inc/Renderer/Shared/Utility/PostProcessUtility.h
	inc/Renderer/Shared/Utility/GpuBufferHelper.h
	inc/Renderer/Shared/Utility/CommonGpuBufferStructs.h
	inc/Renderer/Shared/Utility/AccelerationStructureHelper.h
	inc/Renderer/Shared/Utility/ShaderTableHelper.h
	inc/Renderer/Shared/Utility/BindlessResourceUtility.h
	inc/Renderer/Shared/Utility/MultipleScatterLUT.h
	inc/Renderer/Shared/Utility/MultipleScatterLUTUtility.h
	
	inc/Renderer/Shared/Utility/SpectralUtility.h
	inc/Renderer/Shared/Utility/SpectralData.h

	inc/Renderer/Shared/RenderPipeline/RenderPipeline.h
	inc/Renderer/Shared/RenderPipeline/CommandBufferList.h
	inc/Renderer/Shared/RenderPipeline/RenderPipelineBase.h
	inc/Renderer/Shared/RenderPipeline/RenderPipelineManager.h
	
	inc/Renderer/Shared/RenderPipeline/RenderStage.h
	inc/Renderer/Shared/RenderPipeline/DebugDrawPipeline.h	
	inc/Renderer/Shared/RenderPipeline/PresentPipeline.h
	
	inc/Renderer/Shared/RenderPipeline/TonemapStage.h
	inc/Renderer/Shared/RenderPipeline/SwapChainStage.h
	inc/Renderer/Shared/RenderPipeline/MeshDebugStage.h
	inc/Renderer/Shared/RenderPipeline/CopyTextureStage.h
	
	inc/Renderer/Shared/RenderPipeline/PathTracer/PathIntegratorSubStage.h
	inc/Renderer/Shared/RenderPipeline/PathTracer/PathTracerPipeline.h	
	inc/Renderer/Shared/RenderPipeline/PathTracer/PathTraceStage.h
	inc/Renderer/Shared/RenderPipeline/PathTracer/PathTracerVariables.h
	inc/Renderer/Shared/RenderPipeline/PathTracer/RaytraceCommonResources.h	
	inc/Renderer/Shared/RenderPipeline/PathTracer/CombineSamplesSubStage.h
	inc/Renderer/Shared/RenderPipeline/PathTracer/BackwardsPathIntegratorSubStage.h	
	inc/Renderer/Shared/RenderPipeline/PathTracer/BidirectionalPathIntegratorSubStage.h	
	
	inc/Renderer/Shared/RenderPipeline/Realtime/RealtimePipeline.h
	inc/Renderer/Shared/RenderPipeline/Realtime/RealtimeSceneResources.h
	inc/Renderer/Shared/RenderPipeline/Realtime/RealtimeVariables.h
	inc/Renderer/Shared/RenderPipeline/Realtime/DeferredMaterialsStage.h
	inc/Renderer/Shared/RenderPipeline/Realtime/VisibilityDebugResolveStage.h
)

set(SOURCE
	src/Material.cpp
	src/RenderObject.cpp
	src/MeshUtility.cpp
	
	src/Shared/CRendererConfiguration.cpp
	src/Shared/RenderObjectManager.cpp
	src/Shared/RenderObjectProxy.cpp
	
	src/Shared/MeshManager.cpp
	src/Shared/MeshProxy.cpp
	src/Shared/MeshInternal.cpp
	
	src/Shared/MaterialManager.cpp
	src/Shared/MaterialProxy.cpp
	src/Shared/MaterialInternal.cpp
	
	src/Shared/LightManager.cpp
	src/Shared/LightProxy.cpp
	
	src/Shared/BufferImpl.cpp
	src/Shared/TextureImpl.cpp
	src/Shared/CRenderer.cpp
	src/Shared/ReadbackManager.cpp
	src/Shared/RenderView.cpp
	src/Shared/BindlessTextureManager.cpp
	src/Shared/BindlessBufferManager.cpp
	src/Shared/BindlessMaterialManager.cpp
	src/Shared/BindlessMeshManager.cpp
	src/Shared/SceneInstanceData.cpp
	src/Shared/SceneGpuData.cpp
	src/Shared/RendererCache.cpp

	src/Shared/Meshlets/MeshletBuilder.cpp
	src/Shared/Meshlets/MeshletBuildService.cpp

	src/Shared/Utility/RenderUtility.cpp
	src/Shared/Utility/PipelineStateDescriptionUtility.cpp
	src/Shared/Utility/CoreRenderResourcesUtility.cpp
	src/Shared/Utility/RenderResourcesPool.cpp
	src/Shared/Utility/ShaderLibrary.cpp
	src/Shared/Utility/PipelineLayoutHelper.cpp
	src/Shared/Utility/DescriptorSetUtility.cpp
	src/Shared/Utility/PostProcessUtility.cpp
	src/Shared/Utility/BindlessResourceUtility.cpp
	src/Shared/Utility/AccelerationStructureHelper.cpp
	src/Shared/Utility/ShaderTableHelper.cpp
	
	src/Shared/Utility/MultipleScatterLUT.cpp
	
	src/Shared/Utility/SpectralUtility.cpp
	
	src/Shared/RenderPipeline/RenderPipelineBase.cpp
	src/Shared/RenderPipeline/RenderStage.cpp
	
	src/Shared/RenderPipeline/DebugDrawPipeline.cpp
	src/Shared/RenderPipeline/PresentPipeline.cpp
	src/Shared/RenderPipeline/TonemapStage.cpp
	
	src/Shared/RenderPipeline/SwapChainStage.cpp
	src/Shared/RenderPipeline/MeshDebugStage.cpp
	src/Shared/RenderPipeline/CopyTextureStage.cpp
	src/Shared/RenderPipeline/RenderPipelineManager.cpp
	
	src/Shared/RenderPipeline/PathTracer/PathTracerPipeline.cpp
	src/Shared/RenderPipeline/PathTracer/PathTraceStage.cpp
	src/Shared/RenderPipeline/PathTracer/PathTracerVariables.cpp
	src/Shared/RenderPipeline/PathTracer/RaytraceCommonResources.cpp
	src/Shared/RenderPipeline/PathTracer/CombineSamplesSubStage.cpp
	src/Shared/RenderPipeline/PathTracer/BackwardsPathIntegratorSubStage.cpp
	src/Shared/RenderPipeline/PathTracer/BidirectionalPathIntegratorSubStage.cpp
	
	src/Shared/RenderPipeline/Realtime/RealtimePipeline.cpp
	src/Shared/RenderPipeline/Realtime/RealtimeSceneResources.cpp
	src/Shared/RenderPipeline/Realtime/RealtimeVariables.cpp
	src/Shared/RenderPipeline/Realtime/DeferredMaterialsStage.cpp
	src/Shared/RenderPipeline/Realtime/VisibilityDebugResolveStage.cpp

)

set(SHADER_SHARED_HEADERS
	shaders/sharedIncludes/

)

add_library(Renderer SHARED)

generateVSFilters("${HEADERS}" ${CMAKE_CURRENT_SOURCE_DIR})
generateVSFilters("${SOURCE}" ${CMAKE_CURRENT_SOURCE_DIR})

target_sources(Renderer PRIVATE ${SOURCE} ${HEADERS})

target_include_directories(Renderer PUBLIC inc ${SHADER_SHARED_HEADERS})
target_link_libraries(Renderer PUBLIC Gfx)

#meshoptimizer
set(MESHOPT_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(MESHOPT_INSTALL OFF CACHE BOOL "" FORCE)
if(NOT TARGET meshoptimizer)
	add_subdirectory("${YAPT_EXTERNALS_PATH}/meshoptimizer" "${CMAKE_BINARY_DIR}/External/meshoptimizer" EXCLUDE_FROM_ALL)
endif()
target_link_libraries(Renderer PRIVATE meshoptimizer)

target_compile_definitions(Renderer 
		PRIVATE
			RENDERER_MODULE
	)
	
#####################SHADER SOURCES###################################
set(SHADER_FOLDER "shaders")
#shader sources (TODO: check if there is a better way to have shaders show up in IDE. It seems that if they are just added as sources to renderer, FXC is actually invoked on them :/
file(GLOB_RECURSE SHADERS_SOURCES ${SHADER_FOLDER}/*.*)

add_custom_target( Shaders SOURCES ${SHADERS_SOURCES})
#every module copies its shaders to Bin/shaders/<Module>. The folder is wiped first so a moved or deleted shader can't be picked up from a stale copy
set(RENDERER_SHADER_OUTPUT_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders/Renderer)
add_custom_target(CopyShadersToBin ALL
	COMMAND ${CMAKE_COMMAND} -E rm -rf ${RENDERER_SHADER_OUTPUT_DIR}
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/shaders ${RENDERER_SHADER_OUTPUT_DIR}
	)
add_dependencies(Renderer CopyShadersToBin)
#####################SHADER SOURCES###################################
