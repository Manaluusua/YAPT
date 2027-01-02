#ifndef REFLECTION_TYPES_H
#define REFLECTION_TYPES_H

//shared by C++ and HLSL, see ReflectionStage

#define REFLECTION_GROUP_SIZE 8

//_DEBUG.Reflections.History: where a pixel looks for the light of previous frames
#define REFLECTION_HISTORY_OFF 0
#define REFLECTION_HISTORY_SURFACE 1 //where the reflecting surface was
#define REFLECTION_HISTORY_REFLECTED 2 //where the reflected point was

//how the way of a ray on the screen ended. Also the counters of _DEBUG.Reflections.LogStats, one uint each
#define SCREEN_RAY_HIT 0
#define SCREEN_RAY_SKY 1
#define SCREEN_RAY_LEFT_SCREEN 2 //or came behind the camera
#define SCREEN_RAY_BEHIND 3 //behind a surface all the way to the far plane
#define SCREEN_RAY_OUT_OF_STEPS 4
#define REFLECTION_STATS_STEPS 5 //of all rays
#define REFLECTION_STATS_COUNTERS 6

#endif
