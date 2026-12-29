project(SkinningTest)

#lands in Bin/<Config> next to Renderer.dll and the graphics backends, which are loaded at runtime
add_executable(SkinningTest SkinningTest.cpp)
target_link_libraries(SkinningTest PRIVATE Common Renderer winmm)
target_include_directories(SkinningTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/shaders)

set(SKINNING_TEST_SHADER_OUTPUT_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders/SkinningTest)
add_custom_target(CopySkinningTestShadersToBin ALL
	COMMAND ${CMAKE_COMMAND} -E rm -rf ${SKINNING_TEST_SHADER_OUTPUT_DIR}
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/shaders ${SKINNING_TEST_SHADER_OUTPUT_DIR}
	)
add_dependencies(SkinningTest CopySkinningTestShadersToBin)
