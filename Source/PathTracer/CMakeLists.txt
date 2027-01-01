include("../../CMakeCommon.txt")

project(PathTracer)

set(HEADERS
	inc/PathTracer/CommonDefines.h
	inc/PathTracer/PathTracerModule.h

	inc_private/PathTracer/PathTracerPipeline.h
	inc_private/PathTracer/PathTraceStage.h
	inc_private/PathTracer/PathTracerVariables.h
	inc_private/PathTracer/PathIntegratorSubStage.h
	inc_private/PathTracer/BackwardsPathIntegratorSubStage.h
	inc_private/PathTracer/BidirectionalPathIntegratorSubStage.h
	inc_private/PathTracer/CombineSamplesSubStage.h
	inc_private/PathTracer/RaytraceCommonResources.h
	inc_private/PathTracer/EnvironmentImportanceMap.h
)

set(SOURCE
	src/PathTracerModule.cpp
	src/PathTracerPipeline.cpp
	src/PathTraceStage.cpp
	src/PathTracerVariables.cpp
	src/BackwardsPathIntegratorSubStage.cpp
	src/BidirectionalPathIntegratorSubStage.cpp
	src/CombineSamplesSubStage.cpp
	src/RaytraceCommonResources.cpp
	src/EnvironmentImportanceMap.cpp
)

add_library(PathTracer SHARED)

generateVSFilters("${HEADERS}" ${CMAKE_CURRENT_SOURCE_DIR})
generateVSFilters("${SOURCE}" ${CMAKE_CURRENT_SOURCE_DIR})

target_sources(PathTracer PRIVATE ${SOURCE} ${HEADERS})

#only PathTracerModule.h is public, the rest is free to use STL in its layouts
target_include_directories(PathTracer PUBLIC inc PRIVATE inc_private shaders)
target_link_libraries(PathTracer PUBLIC Common Renderer)

target_compile_definitions(PathTracer
		PRIVATE
			PATHTRACER_MODULE
	)

#####################SHADER SOURCES###################################
#globbed for IDE visibility only
file(GLOB_RECURSE PATHTRACER_SHADER_SOURCES shaders/*.*)
add_custom_target(PathTracerShaders SOURCES ${PATHTRACER_SHADER_SOURCES})

#wiped first so a moved or deleted shader can't be picked up from a stale copy
set(PATHTRACER_SHADER_OUTPUT_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders/PathTracer)
add_custom_target(CopyPathTracerShadersToBin ALL
	COMMAND ${CMAKE_COMMAND} -E rm -rf ${PATHTRACER_SHADER_OUTPUT_DIR}
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/shaders ${PATHTRACER_SHADER_OUTPUT_DIR}
	)
add_dependencies(PathTracer CopyPathTracerShadersToBin)
#####################SHADER SOURCES###################################
