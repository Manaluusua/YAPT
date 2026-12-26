project(AnimationTest)

add_executable(AnimationTest AnimationTest.cpp)
target_link_libraries(AnimationTest PRIVATE Common Animation)
