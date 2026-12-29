include("../../CMakeCommon.txt")

project(Animation)

set(HEADERS
	inc/Animation/CommonDefines.h
	inc/Animation/Skeleton.h
	inc/Animation/Skin.h
	inc/Animation/AnimationClip.h
	inc/Animation/BoneMask.h
	inc/Animation/Retargeting.h
	inc/Animation/Animator.h
	inc/Animation/SkinningGroup.h
	inc/Animation/AnimationSystem.h

	inc_private/Animation/CSkeleton.h
	inc_private/Animation/CSkin.h
	inc_private/Animation/CAnimationClip.h
	inc_private/Animation/CBoneMask.h
	inc_private/Animation/BoneLabels.h
	inc_private/Animation/Retargeter.h
	inc_private/Animation/BoundClip.h
	inc_private/Animation/RootMotion.h
	inc_private/Animation/Motion.h
	inc_private/Animation/AnimationLayer.h
	inc_private/Animation/CSkinningGroup.h
	inc_private/Animation/CAnimator.h
	inc_private/Animation/PoseEvaluation.h
	inc_private/Animation/CAnimationSystem.h
)

set(SOURCE
	src/CSkeleton.cpp
	src/CSkin.cpp
	src/CAnimationClip.cpp
	src/CBoneMask.cpp
	src/BoneLabels.cpp
	src/Retargeter.cpp
	src/BoundClip.cpp
	src/RootMotion.cpp
	src/Motion.cpp
	src/AnimationLayer.cpp
	src/CSkinningGroup.cpp
	src/CAnimator.cpp
	src/PoseEvaluation.cpp
	src/CAnimationSystem.cpp
)

add_library(Animation SHARED)

generateVSFilters("${HEADERS}" ${CMAKE_CURRENT_SOURCE_DIR})
generateVSFilters("${SOURCE}" ${CMAKE_CURRENT_SOURCE_DIR})

target_sources(Animation PRIVATE ${SOURCE} ${HEADERS})

target_include_directories(Animation PUBLIC inc PRIVATE inc_private)
target_link_libraries(Animation PUBLIC Common)

target_compile_definitions(Animation
		PRIVATE
			ANIMATION_MODULE
	)
