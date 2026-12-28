project(RangeAllocatorTest)

add_executable(RangeAllocatorTest RangeAllocatorTest.cpp)
target_link_libraries(RangeAllocatorTest PRIVATE Common)
#for AccelerationStructureMemory.h
target_include_directories(RangeAllocatorTest PRIVATE ${CMAKE_SOURCE_DIR}/Source/Gfx/inc_private)
