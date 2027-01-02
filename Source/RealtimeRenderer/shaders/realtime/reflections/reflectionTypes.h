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
//what the ray traced ones brought
#define REFLECTION_STATS_RAYS_SCREEN 6 //lit color of a surface that the camera sees too
#define REFLECTION_STATS_RAYS_CACHE 7 //light from the world cache
#define REFLECTION_STATS_RAYS_UNKNOWN 8 //the cache has no light there yet
#define REFLECTION_STATS_RAYS_SKY 9
#define REFLECTION_STATS_COUNTERS 10

//counters of the list of rays that are ray traced, one uint each
#define REFLECTION_RAYS_ADDED 0 //so far, 0 between frames
#define REFLECTION_RAYS_TO_TRACE 1
#define REFLECTION_RAYS_COUNTERS 2
#define REFLECTION_RAYS_PER_GROUP 64
#define REFLECTION_RAY_GROUPS_PER_ROW 32768

#endif
