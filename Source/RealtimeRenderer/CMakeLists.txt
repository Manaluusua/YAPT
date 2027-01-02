include("../../CMakeCommon.txt")

project(RealtimeRenderer)

set(HEADERS
	inc/RealtimeRenderer/CommonDefines.h
	inc/RealtimeRenderer/RealtimeRendererModule.h

	inc_private/RealtimeRenderer/RealtimePipeline.h
	inc_private/RealtimeRenderer/RealtimeSceneResources.h
	inc_private/RealtimeRenderer/RealtimeFrameHistory.h
	inc_private/RealtimeRenderer/RealtimeInstanceMotion.h
	inc_private/RealtimeRenderer/RealtimeMotionStage.h
	inc_private/RealtimeRenderer/RealtimeSurfaceStage.h
	inc_private/RealtimeRenderer/RealtimeGIData.h
	inc_private/RealtimeRenderer/RealtimeGIChanges.h
	inc_private/RealtimeRenderer/RealtimeLightTree.h
	inc_private/RealtimeRenderer/GIEnvironmentStage.h
	inc_private/RealtimeRenderer/GIReferenceStage.h
	inc_private/RealtimeRenderer/WorldCacheStage.h
	inc_private/RealtimeRenderer/ScreenProbeStage.h
	inc_private/RealtimeRenderer/GIPixelStage.h
	inc_private/RealtimeRenderer/GIDebugViewStage.h
	inc_private/RealtimeRenderer/RealtimeVariables.h
	inc_private/RealtimeRenderer/DeferredMaterialsStage.h
	inc_private/RealtimeRenderer/RealtimeLightData.h
	inc_private/RealtimeRenderer/RealtimeLightingStage.h
	inc_private/RealtimeRenderer/SubsurfaceScatteringStage.h
	inc_private/RealtimeRenderer/LightingCompositeStage.h
	inc_private/RealtimeRenderer/ReflectionStage.h
	inc_private/RealtimeRenderer/RealtimeLightCullEntriesStage.h
	inc_private/RealtimeRenderer/RealtimeLightGridStage.h
	inc_private/RealtimeRenderer/ShadowViewManager.h
	inc_private/RealtimeRenderer/ShadowRequestStage.h
	inc_private/RealtimeRenderer/ShadowPoseStage.h
	inc_private/RealtimeRenderer/ShadowAtlasStage.h
	inc_private/RealtimeRenderer/ShadowRasterStage.h
	inc_private/RealtimeRenderer/VisibilityDebugResolveStage.h
)

set(SOURCE
	src/RealtimeRendererModule.cpp
	src/RealtimePipeline.cpp
	src/RealtimeSceneResources.cpp
	src/RealtimeFrameHistory.cpp
	src/RealtimeInstanceMotion.cpp
	src/RealtimeMotionStage.cpp
	src/RealtimeSurfaceStage.cpp
	src/RealtimeGIData.cpp
	src/RealtimeGIChanges.cpp
	src/RealtimeLightTree.cpp
	src/GIEnvironmentStage.cpp
	src/GIReferenceStage.cpp
	src/WorldCacheStage.cpp
	src/ScreenProbeStage.cpp
	src/GIPixelStage.cpp
	src/GIDebugViewStage.cpp
	src/RealtimeVariables.cpp
	src/DeferredMaterialsStage.cpp
	src/RealtimeLightData.cpp
	src/RealtimeLightingStage.cpp
	src/SubsurfaceScatteringStage.cpp
	src/LightingCompositeStage.cpp
	src/ReflectionStage.cpp
	src/RealtimeLightCullEntriesStage.cpp
	src/RealtimeLightGridStage.cpp
	src/ShadowViewManager.cpp
	src/ShadowRequestStage.cpp
	src/ShadowPoseStage.cpp
	src/ShadowAtlasStage.cpp
	src/ShadowRasterStage.cpp
	src/VisibilityDebugResolveStage.cpp
)

add_library(RealtimeRenderer SHARED)

generateVSFilters("${HEADERS}" ${CMAKE_CURRENT_SOURCE_DIR})
generateVSFilters("${SOURCE}" ${CMAKE_CURRENT_SOURCE_DIR})

target_sources(RealtimeRenderer PRIVATE ${SOURCE} ${HEADERS})

#only RealtimeRendererModule.h is public, the rest is free to use STL in its layouts. shaders: headers shared with HLSL (realtime/shadowTypes.h)
target_include_directories(RealtimeRenderer PUBLIC inc PRIVATE inc_private shaders)
target_link_libraries(RealtimeRenderer PUBLIC Common Renderer)

target_compile_definitions(RealtimeRenderer
		PRIVATE
			REALTIMERENDERER_MODULE
	)

#####################SHADER SOURCES###################################
#globbed for IDE visibility only
file(GLOB_RECURSE REALTIMERENDERER_SHADER_SOURCES shaders/*.*)
add_custom_target(RealtimeRendererShaders SOURCES ${REALTIMERENDERER_SHADER_SOURCES})

#wiped first so a moved or deleted shader can't be picked up from a stale copy
set(REALTIMERENDERER_SHADER_OUTPUT_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders/RealtimeRenderer)
add_custom_target(CopyRealtimeRendererShadersToBin ALL
	COMMAND ${CMAKE_COMMAND} -E rm -rf ${REALTIMERENDERER_SHADER_OUTPUT_DIR}
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/shaders ${REALTIMERENDERER_SHADER_OUTPUT_DIR}
	)
add_dependencies(RealtimeRenderer CopyRealtimeRendererShadersToBin)
#####################SHADER SOURCES###################################
