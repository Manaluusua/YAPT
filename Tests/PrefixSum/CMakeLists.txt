project(PrefixSumTest)

#lands in Bin/<Config> next to Renderer.dll and the graphics backends, which are loaded at runtime
add_executable(PrefixSumTest PrefixSumTest.cpp)
target_link_libraries(PrefixSumTest PRIVATE Common Renderer winmm)
