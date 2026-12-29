project(UploadTest)

#lands in Bin/<Config> next to Renderer.dll and the graphics backends, which are loaded at runtime
add_executable(UploadTest UploadTest.cpp)
target_link_libraries(UploadTest PRIVATE Common Renderer winmm)

set(UPLOAD_TEST_SHADER_OUTPUT_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders/UploadTest)
add_custom_target(CopyUploadTestShadersToBin ALL
	COMMAND ${CMAKE_COMMAND} -E rm -rf ${UPLOAD_TEST_SHADER_OUTPUT_DIR}
	COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/shaders ${UPLOAD_TEST_SHADER_OUTPUT_DIR}
	)
add_dependencies(UploadTest CopyUploadTestShadersToBin)
