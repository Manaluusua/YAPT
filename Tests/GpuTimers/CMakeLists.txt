project(GpuTimerTest)

#lands in Bin/<Config> next to Renderer.dll and the graphics backends, which are loaded at runtime
add_executable(GpuTimerTest GpuTimerTest.cpp)
target_link_libraries(GpuTimerTest PRIVATE Common Renderer winmm)
